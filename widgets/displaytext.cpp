#include "displaytext.h"
#include "Theme.hpp"

#include <vector>
#include <algorithm>
#include <array>

#include <QAudio>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include "widgets/AlertSound.hpp"
#include <QDir>
#include <QCoreApplication>
#include <QTimer>
#include <QPointer>
#include <QMouseEvent>
#include <QDateTime>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextBlock>
#include <QMenu>
#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListIterator>
#include <QScrollBar>
#include <QToolButton>
#include <QResizeEvent>

#include "Configuration.hpp"
#include "DecodeRuleSettings.hpp"
#include "Radio.hpp"
#include "Decoder/decodedtext.h"
#include "Network/LotWUsers.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "logbook/logbook.h"
#include "Logger.hpp"

#include "qt_helpers.hpp"
#include "moc_displaytext.cpp"

bool play_CQ = false;
bool play_MyCall = false;
bool play_DXCC = false;
bool play_DXCCOB = false;
bool play_Grid = false;
bool play_GridOB = false;
bool play_Continent = false;
bool play_ContinentOB = false;
bool play_CQZ = false;
bool play_CQZOB = false;
bool play_ITUZ = false;
bool play_ITUZOB = false;
namespace
{
  using Highlight = DecodeHighlightingModel::Highlight;
  using AlertMask = quint16;

  constexpr AlertMask alertBit (Highlight type)
  {
    return 1U << static_cast<unsigned char> (type);
  }

  struct RowAlert
  {
    Highlight type;
    char const * file;
    int delay_ms;
    bool * pending;
    AlertMask coalesces {};
    AlertMask blocked_by {};
  };

  constexpr AlertMask continent_coalesces {alertBit (Highlight::GridBand) | alertBit (Highlight::CQZoneBand)
                                          | alertBit (Highlight::ITUZoneBand)};
  std::array<RowAlert, 12> const row_alerts {{
    {Highlight::MyCall, "MyCall.wav", 1000, &play_MyCall},
    {Highlight::DXCC, "DXCC.wav", 1200, &play_DXCC, alertBit (Highlight::DXCCBand)},
    {Highlight::DXCCBand, "DXCCOnBand.wav", 1800, &play_DXCCOB,
     0, alertBit (Highlight::DXCC)},
    {Highlight::Continent, "Continent.wav", 1000, &play_Continent,
     continent_coalesces | alertBit (Highlight::ContinentBand)},
    {Highlight::ContinentBand, "ContinentOnBand.wav", 2000, &play_ContinentOB,
     continent_coalesces, alertBit (Highlight::Continent)},
    {Highlight::CQZone, "CQZone.wav", 1500, &play_CQZ, alertBit (Highlight::CQZoneBand)},
    {Highlight::CQZoneBand, "CQZoneOnBand.wav", 1800, &play_CQZOB,
     0, alertBit (Highlight::CQZone)},
    {Highlight::ITUZone, "ITUZone.wav", 1500, &play_ITUZ,
     alertBit (Highlight::ITUZoneBand) | alertBit (Highlight::GridBand)},
    {Highlight::ITUZoneBand, "ITUZoneOnBand.wav", 1900, &play_ITUZOB,
     alertBit (Highlight::GridBand), alertBit (Highlight::ITUZone)},
    {Highlight::Grid, "Grid.wav", 1000, &play_Grid, alertBit (Highlight::GridBand)},
    {Highlight::GridBand, "GridOnBand.wav", 1500, &play_GridOB,
     0, alertBit (Highlight::Grid)},
    {Highlight::CQ, "CQ.wav", 1000, &play_CQ},
  }};

  AlertMask eligibleRowAlerts (DecodeRules::BuiltinRuleSettings const& settings, DecodedText const& message,
                              DecodeClassification const& facts, DisplayText::FormattedDecodeRow const& formatted,
                              bool display_dxcc, bool muted, bool mute_my_call = false)
  {
    if (muted && mute_my_call) return 0;
    AlertMask matches {};
    if (!muted && message.fields ().cq) matches |= alertBit (Highlight::CQ);
    if (formatted.visible_under_cq_only)
      {
        if (formatted.addressed_to_us) matches |= alertBit (Highlight::MyCall);
        if (!muted && formatted.field_highlighting && display_dxcc && facts.worked && facts.entity)
          for (auto const type : facts.highlights)
            if (type != Highlight::CQ && type != Highlight::MyCall) matches |= alertBit (type);
      }

    if (!matches) return 0;
    AlertMask enabled {};
    for (auto const& alert : row_alerts)
      if ((matches & alertBit (alert.type)) && settings.enabled (DecodeRules::builtin_alert_key (alert.type))) enabled |= alertBit (alert.type);
    return enabled;
  }

  bool rowAlertsEnabled (Configuration const& config, bool include_my_call = true)
  {
    if (!config.alert_Enabled ()) return false;
    auto const& settings = config.builtin_decode_rules ();
    return std::any_of (row_alerts.cbegin (), row_alerts.cend (), [&settings, include_my_call] (RowAlert const& alert) {
      return (include_my_call || alert.type != Highlight::MyCall) && settings.enabled (DecodeRules::builtin_alert_key (alert.type));
    });
  }
}

using SpecOp = Configuration::SpecialOperatingActivity;

DisplayText::DisplayText(QWidget *parent)
  : QTextEdit(parent)
  , m_config {nullptr}
  , erase_action_ {new QAction {tr ("&Erase"), this}}
  , pressed_button_ {Qt::NoButton}
  , click_state_ {ClickState::None}
  , high_volume_ {false}
  , sticky_scroll_enabled_ {false}
  , following_live_activity_ {true}
  , modified_vertical_scrollbar_max_ {-1}
  , return_to_live_button_ {new QToolButton {viewport ()}}
  , hide_confirmation_strip_ {new QFrame {viewport ()}}
  , hide_confirmation_label_ {new QLabel {hide_confirmation_strip_}}
  , hide_confirmation_secondary_ {new QToolButton {hide_confirmation_strip_}}
  , hide_confirmation_undo_ {new QToolButton {hide_confirmation_strip_}}
  , hide_confirmation_close_ {new QToolButton {hide_confirmation_strip_}}
  , live_scroll_position_ {0}
{
  setReadOnly (true);
  setUndoRedoEnabled (false);
  viewport ()->setCursor (Qt::ArrowCursor);
  setWordWrapMode (QTextOption::NoWrap);

  // max lines to limit heap usage
  document ()->setMaximumBlockCount (5000);

  connect (this, &DisplayText::customContextMenuRequested, this, &DisplayText::showContextMenu);
  connect (erase_action_, &QAction::triggered, this, &DisplayText::erase);

  hide_confirmation_strip_->setObjectName (QStringLiteral ("hideConfirmationStrip"));
  hide_confirmation_strip_->setFrameShape (QFrame::StyledPanel);
  hide_confirmation_strip_->setAutoFillBackground (true);
  hide_confirmation_strip_->setCursor (Qt::ArrowCursor);
  Theme::setState (hide_confirmation_strip_, Theme::State::Information);
  auto * strip_layout = new QHBoxLayout {hide_confirmation_strip_};
  strip_layout->setContentsMargins (8, 3, 6, 3);
  strip_layout->setSpacing (6);
  hide_confirmation_label_->setObjectName (QStringLiteral ("hideConfirmationLabel"));
  hide_confirmation_label_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  hide_confirmation_secondary_->setObjectName (QStringLiteral ("hideConfirmationSecondaryButton"));
  hide_confirmation_secondary_->setAutoRaise (true);
  hide_confirmation_secondary_->setFocusPolicy (Qt::TabFocus);
  hide_confirmation_undo_->setObjectName (QStringLiteral ("hideConfirmationUndoButton"));
  hide_confirmation_undo_->setText (tr ("Undo"));
  hide_confirmation_undo_->setAutoRaise (true);
  hide_confirmation_undo_->setFocusPolicy (Qt::TabFocus);
  hide_confirmation_close_->setObjectName (QStringLiteral ("hideConfirmationCloseButton"));
  hide_confirmation_close_->setText (QStringLiteral ("×"));
  hide_confirmation_close_->setAccessibleName (tr ("Dismiss notification"));
  hide_confirmation_close_->setToolTip (tr ("Dismiss"));
  hide_confirmation_close_->setAutoRaise (true);
  hide_confirmation_close_->setFocusPolicy (Qt::TabFocus);
  strip_layout->addWidget (hide_confirmation_label_, 1);
  strip_layout->addWidget (hide_confirmation_secondary_);
  strip_layout->addWidget (hide_confirmation_undo_);
  strip_layout->addWidget (hide_confirmation_close_);
  hide_confirmation_strip_->hide ();
  hide_confirmation_strip_->installEventFilter (this);
  hide_confirmation_secondary_->installEventFilter (this);
  hide_confirmation_undo_->installEventFilter (this);
  hide_confirmation_close_->installEventFilter (this);
  hide_confirmation_timer_.setSingleShot (true);
  hide_confirmation_timer_.setInterval (8000);
  connect (&hide_confirmation_timer_, &QTimer::timeout, this, &DisplayText::dismissHideConfirmation);
  connect (hide_confirmation_close_, &QToolButton::clicked, this, &DisplayText::dismissHideConfirmation);
  connect (hide_confirmation_secondary_, &QToolButton::clicked, this, [this] {
      auto callback = std::move (hide_confirmation_on_secondary_);
      dismissHideConfirmation ();
      if (callback) callback ();
    });
  connect (hide_confirmation_undo_, &QToolButton::clicked, this, [this] {
      auto callback = std::move (hide_confirmation_on_undo_);
      dismissHideConfirmation ();
      if (callback) callback ();
    });

  return_to_live_button_->setObjectName (QStringLiteral ("returnToLiveActivityButton"));
  return_to_live_button_->setText (tr ("Return to live activity"));
  return_to_live_button_->setToolButtonStyle (Qt::ToolButtonTextOnly);
  return_to_live_button_->setAutoRaise (false);
  return_to_live_button_->setFocusPolicy (Qt::StrongFocus);
  return_to_live_button_->setCursor (Qt::ArrowCursor);
  return_to_live_button_->setToolTip (tr ("Return to the live activity position"));
  return_to_live_button_->setAccessibleDescription (
      tr ("Live activity is paused while earlier entries are visible."));
  return_to_live_button_->hide ();
  connect (return_to_live_button_, &QToolButton::clicked, this, &DisplayText::scrollToLiveActivity);
  connect (verticalScrollBar (), &QScrollBar::sliderMoved, this, &DisplayText::userScrolledTo);
  connect (verticalScrollBar (), &QScrollBar::actionTriggered, this, [this] (int) {
      userScrolledTo (verticalScrollBar ()->sliderPosition ());
    });
  connect (verticalScrollBar (), &QScrollBar::valueChanged, this, [this] (int) {
      updateReturnToLiveButton ();
    });
  connect (verticalScrollBar (), &QScrollBar::rangeChanged, this, &DisplayText::scrollRangeChanged);
}

void DisplayText::set_configuration (Configuration const * configuration, bool high_volume)
{
  disconnect (vertical_scroll_connection_);
  disconnect (configuration_connection_);
  m_config = configuration;
  high_volume_ = high_volume;
  sticky_scroll_enabled_ = true;
  following_live_activity_ = true;
  live_scroll_position_ = verticalScrollBar ()->value ();
  if (configuration)
    {
      configuration_connection_ = connect (configuration, &Configuration::decodes_from_top_changed,
                                            this, [this] (bool enabled) {
                                              if (high_volume_ && enabled)
                                                {
                                                  following_live_activity_ = true;
                                                }
                                              updateReturnToLiveButton ();
                                            });
    }
  updateReturnToLiveButton ();
}

void DisplayText::clear ()
{
  if (click_state_ == ClickState::Captured)
    {
      click_state_ = ClickState::Canceled;
    }
  following_live_activity_ = true;
  live_scroll_position_ = 0;
  last_decoded_cursor_ = {};
  QTextEdit::clear ();
  updateReturnToLiveButton ();
}

void DisplayText::erase ()
{
  clear ();
  Q_EMIT erased ();
}

bool DisplayText::decodesFromTop () const
{
  return high_volume_ && m_config && m_config->decodes_from_top ();
}

bool DisplayText::stickyScrollEnabled () const
{
  return sticky_scroll_enabled_ && !decodesFromTop ();
}

void DisplayText::userScrolledTo (int position)
{
  if (stickyScrollEnabled ())
    {
      following_live_activity_ = position == live_scroll_position_;
      updateReturnToLiveButton ();
    }
}

void DisplayText::scrollRangeChanged (int, int maximum)
{
  if (stickyScrollEnabled ())
    {
      live_scroll_position_ = maximum;
      if (following_live_activity_)
        {
          verticalScrollBar ()->setValue (live_scroll_position_);
        }
    }
  updateReturnToLiveButton ();
}

void DisplayText::scrollToLiveActivity ()
{
  auto * vertical_scroll_bar = verticalScrollBar ();
  live_scroll_position_ = qBound (vertical_scroll_bar->minimum (), live_scroll_position_
                                  , vertical_scroll_bar->maximum ());
  following_live_activity_ = true;
  vertical_scroll_bar->setValue (live_scroll_position_);
  updateReturnToLiveButton ();
}

void DisplayText::updateReturnToLiveButton ()
{
  auto const * vertical_scroll_bar = verticalScrollBar ();
  auto const hint = return_to_live_button_->sizeHint ();
  auto const margin = 3;
  auto const available_width = qMax (0, viewport ()->width () - 2 * margin);
  auto const available_height = qMax (0, viewport ()->height () - 2 * margin);
  auto const button_height = qMin (qMax (hint.height (), qMax (20, vertical_scroll_bar->sizeHint ().width ()))
                                   , available_height);
  auto const button_width = qMin (hint.width () + 8, available_width);
  return_to_live_button_->resize (button_width, button_height);
  int y = qMax (margin, viewport ()->height () - button_height - margin);
  if (hide_confirmation_strip_->isVisible ())
    {
      auto const strip_right = hide_confirmation_strip_->x () + hide_confirmation_strip_->width () + margin;
      auto const button_left = qMax (margin, viewport ()->width () - button_width - margin);
      if (button_left < strip_right)
        y = qMax (margin, hide_confirmation_strip_->y () - button_height - margin);
    }
  return_to_live_button_->move (qMax (margin, viewport ()->width () - button_width - margin), y);
  auto const wanted = stickyScrollEnabled ()
    && vertical_scroll_bar->maximum () > vertical_scroll_bar->minimum ()
    && !following_live_activity_
    && button_width > 0
    && button_height > 0;
  if (wanted)
    {
      return_to_live_button_->raise ();
    }
  else if (return_to_live_button_->hasFocus ()
           || (window () && window ()->focusWidget () == return_to_live_button_))
    {
      setFocus (Qt::OtherFocusReason);
    }
  return_to_live_button_->setVisible (wanted);
}

void DisplayText::updateHideConfirmationStrip ()
{
  if (!hide_confirmation_strip_->isVisible ()) return;
  auto const margin = 4;
  auto const hint = hide_confirmation_strip_->sizeHint ();
  auto const max_width = qMax (0, viewport ()->width () - 2 * margin);
  auto const width = qMin (hint.width (), max_width);
  auto const height = qMin (hint.height (), qMax (0, viewport ()->height () - 2 * margin));
  hide_confirmation_strip_->resize (width, height);
  hide_confirmation_strip_->move (margin, qMax (margin, viewport ()->height () - height - margin));
  hide_confirmation_strip_->raise ();
  updateReturnToLiveButton ();
}

void DisplayText::setHiddenStationQuery (std::function<bool (QString const&)> query)
{
  hidden_station_query_ = std::move (query);
}

void DisplayText::setHiddenPortableQuery (std::function<bool (QString const&)> query)
{
  hidden_portable_query_ = std::move (query);
}

void DisplayText::setKnownPrefixResolver (std::function<bool (QString const&)> resolver)
{
  known_prefix_resolver_ = std::move (resolver);
}

void DisplayText::showHideConfirmation (QString const& text,
                                        QString const& secondaryLabel,
                                        std::function<void ()> onSecondary,
                                        std::function<void ()> onUndo)
{
  hide_confirmation_label_->setText (text);
  hide_confirmation_label_->setToolTip (text);
  hide_confirmation_on_secondary_ = std::move (onSecondary);
  hide_confirmation_on_undo_ = std::move (onUndo);
  hide_confirmation_secondary_->setText (secondaryLabel);
  hide_confirmation_secondary_->setVisible (!secondaryLabel.isEmpty () && static_cast<bool> (hide_confirmation_on_secondary_));
  hide_confirmation_undo_->setVisible (static_cast<bool> (hide_confirmation_on_undo_));
  hide_confirmation_strip_->setVisible (true);
  updateHideConfirmationStrip ();
  if (!hide_confirmation_strip_->underMouse () && !hide_confirmation_strip_->isAncestorOf (focusWidget ()))
    hide_confirmation_timer_.start ();
}

void DisplayText::dismissHideConfirmation ()
{
  hide_confirmation_timer_.stop ();
  hide_confirmation_on_secondary_ = {};
  hide_confirmation_on_undo_ = {};
  bool const had_focus = hide_confirmation_strip_->isAncestorOf (focusWidget ());
  hide_confirmation_strip_->hide ();
  if (had_focus) setFocus (Qt::OtherFocusReason);
  updateReturnToLiveButton ();
}

bool DisplayText::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == hide_confirmation_strip_
      || watched == hide_confirmation_secondary_
      || watched == hide_confirmation_undo_
      || watched == hide_confirmation_close_)
    {
      switch (event->type ())
        {
        case QEvent::Enter:
        case QEvent::FocusIn:
          hide_confirmation_timer_.stop ();
          break;
        case QEvent::Leave:
        case QEvent::FocusOut:
          if (hide_confirmation_strip_->isVisible ()
              && !hide_confirmation_strip_->underMouse ()
              && !hide_confirmation_strip_->isAncestorOf (focusWidget ()))
            hide_confirmation_timer_.start ();
          break;
        case QEvent::KeyPress:
          if (static_cast<QKeyEvent *> (event)->key () == Qt::Key_Escape)
            {
              dismissHideConfirmation ();
              // Forward Escape so MainWindow's Halt Tx shortcut remains reachable.
              return false;
            }
          break;
        default:
          break;
        }
    }
  return QTextEdit::eventFilter (watched, event);
}

void DisplayText::resizeEvent (QResizeEvent * e)
{
  QTextEdit::resizeEvent (e);
  updateHideConfirmationStrip ();
  updateReturnToLiveButton ();
}

void DisplayText::setContentFont(QFont const& font)
{
  auto const preserve_view = stickyScrollEnabled () && !following_live_activity_;
  QTextCursor view_anchor;
  int anchor_offset {0};
  if (preserve_view)
    {
      view_anchor = cursorForPosition (QPoint {1, 1});
      anchor_offset = cursorRect (view_anchor).top ();
    }

  char_font_ = font;
  QTextCursor cursor {document ()};
  cursor.select (QTextCursor::Document);
  cursor.beginEditBlock ();
  auto char_format = cursor.charFormat ();
  char_format.setFont (char_font_);
  cursor.mergeCharFormat (char_format);
  cursor.clearSelection ();
  cursor.movePosition (QTextCursor::End);

  // position so viewport scrolled to left
  cursor.movePosition (QTextCursor::Up);
  cursor.movePosition (QTextCursor::StartOfLine);
  cursor.endEditBlock ();

  auto * vertical_scroll_bar = verticalScrollBar ();
  if (!stickyScrollEnabled () || following_live_activity_)
    {
      if (!decodesFromTop ())
        {
          setTextCursor (cursor);
          ensureCursorVisible ();
        }
      if (stickyScrollEnabled ())
        {
          live_scroll_position_ = vertical_scroll_bar->value ();
        }
    }
  else
    {
      vertical_scroll_bar->setValue (vertical_scroll_bar->value ()
                                     + cursorRect (view_anchor).top () - anchor_offset);
      if (!decodesFromTop ())
        {
          live_scroll_position_ = vertical_scroll_bar->maximum ();
        }
    }
  updateReturnToLiveButton ();
}

void DisplayText::captureClick (QMouseEvent const * event)
{
  auto cursor = cursorForPosition (event->pos ());
  pressed_line_ = cursor.block ().text ();
  auto const click_position = cursor.position () - cursor.block ().position ();
  cursor.select (QTextCursor::WordUnderCursor);
  pressed_word_ = cursor.selectedText ();
  auto token_start = click_position;
  auto token_end = click_position;
  while (token_start > 0 && !pressed_line_.at (token_start - 1).isSpace ())
    {
      --token_start;
    }
  while (token_end < pressed_line_.size () && !pressed_line_.at (token_end).isSpace ())
    {
      ++token_end;
    }
  pressed_token_ = pressed_line_.mid (token_start, token_end - token_start);
  pressed_button_ = event->button ();
  click_state_ = ClickState::Captured;
}

void DisplayText::mousePressEvent (QMouseEvent * event)
{
  captureClick (event);
  QTextEdit::mousePressEvent (event);
}

void DisplayText::mouseDoubleClickEvent (QMouseEvent * event)
{
  if (click_state_ == ClickState::Canceled)
    {
      pressed_button_ = Qt::NoButton;
      click_state_ = ClickState::None;
      return;
    }

  if (click_state_ == ClickState::None || pressed_button_ != event->button ())
    {
      captureClick (event);
    }

  auto const line = pressed_line_;
  auto const word = pressed_word_;
  pressed_button_ = Qt::NoButton;
  click_state_ = ClickState::None;
  auto const token = pressed_token_;
  Q_EMIT selectCallsign (line, word, event->modifiers (), token);
}

void DisplayText::insertLineSpacer(QString const& line)
{
  insertStyledText (line, {{}, Theme::Text::Separator});
}

namespace
{
  using Highlight = DecodeHighlightingModel::Highlight;
  using highlight_types = DecodeHighlightingModel::HighlightTypes;
  using ResolvedHighlight = DecodeHighlightingModel::ResolvedHighlight;
  Highlight set_colours (Configuration const * config, ResolvedHighlight& colors, highlight_types const& types)
  {
    if (config) colors = DecodeHighlightingModel::resolve_colors (config->decode_highlighting ().items (), types, colors);
    return colors.type_;
  }

  constexpr auto text_style = QTextFormat::UserProperty + 1;
  constexpr auto span_style = QTextFormat::UserProperty + 2;
  constexpr auto rule_sender_span = QTextFormat::UserProperty + 3;
  constexpr auto custom_span_style = QTextFormat::UserProperty + 4;

  void paint_span (QTextCharFormat& format, Theme::TextStyle const& style, bool custom_sender = false)
  {
    DecodeHighlightingModel::apply_span_format (format, style);
    format.setProperty (custom_sender ? custom_span_style : span_style, Theme::saveTextStyle (style));
  }
}

struct DisplayText::DecodedRowData final : QTextBlockUserData
{
  DecodedRowData (FormattedDecodeRow const& row, DecodedText const& decoded,
                  DecodeClassification const& facts, QString const& receive_mode)
    : payload_start {row.payload_start}, payload_end {row.payload_end}
  {
    if (!decoded.hasValidHeader () || decoded.isTX () || facts.sender.isEmpty ()) return;
    sender = facts.sender;
    grid = facts.grid;
    payload = decoded.payload ();
    mode = receive_mode;
    frequency = decoded.frequencyOffset ();
    snr = decoded.snr ();
    time_seconds = decoded.timeInSeconds ();
  }

  // JttyReceiveLine::Tag shares the document's single user data slot per block.
  static DecodedRowData const * get (QTextBlock const& block)
  {
    return block.isValid () ? dynamic_cast<DecodedRowData const *> (block.userData ()) : nullptr;
  }

  int payload_start;
  int payload_end;
  QString sender;
  QString grid;
  QString payload;
  QString mode;
  int frequency {};
  int snr {};
  unsigned time_seconds {};
};

void DisplayText::contextMenuEvent (QContextMenuEvent * event)
{
  Q_EMIT customContextMenuRequested (event->reason () == QContextMenuEvent::Keyboard
                                     ? QPoint {-1, -1} : event->pos ());
}

void DisplayText::showContextMenu (QPoint const& position)
{
  bool const keyboard = position == QPoint {-1, -1};
  auto const cursor = keyboard ? textCursor () : cursorForPosition (position);
  auto const rect = cursorRect (cursor);
  auto const point = keyboard ? rect.center () : position;
  auto const block = cursor.block ();
  auto const * data = DecodedRowData::get (block);
  QPointer<QMenu> menu {createStandardContextMenu (point)};
  if (!menu) return;
  menu->addAction (erase_action_);

  // cursorForPosition snaps empty space to the nearest character.
  bool const on_text = viewport ()->rect ().contains (point)
    && point.y () >= rect.top () && point.y () <= rect.bottom ()
    && (!cursor.atBlockStart () || point.x () >= rect.left ())
    && (!cursor.atBlockEnd () || point.x () <= rect.right ());
  if (data && !data->sender.isEmpty () && (keyboard || on_text))
    {
      auto const row = *data;
      auto const line = block.text ();
      auto * before = menu->actions ().first ();
      auto const insert = [&] (QString const& title, auto handler) {
        auto * action = new QAction {title, menu.data ()};
        menu->insertAction (before, action);
        connect (action, &QAction::triggered, this, handler);
      };
      auto const copy = [&] (QString const& title, QString const& text) {
        insert (title, [text] {
          if (auto * clipboard = QGuiApplication::clipboard ()) clipboard->setText (text);
        });
      };
      insert (tr ("Select %1 (no Tx)").arg (row.sender), [this, row] {
        Q_EMIT selectStationWithoutTx (row.sender, row.grid, row.mode, row.frequency, row.snr, row.time_seconds);
      });
      menu->insertSeparator (before);
      copy (tr ("Copy Callsign"), row.sender);
      if (!row.grid.isEmpty ()) copy (tr ("Copy Grid"), row.grid);
      copy (tr ("Copy Message"), row.payload.isEmpty () ? line : row.payload);
      menu->insertSeparator (before);

      auto const call = row.sender;
      bool const hidden = hidden_station_query_ && hidden_station_query_ (call);
      if (hidden)
        insert (tr ("Unhide %1").arg (call), [this, call] { Q_EMIT unhideStationRequested (call); });
      else
        insert (tr ("Hide %1").arg (call), [this, call] { Q_EMIT hideStationRequested (call, false); });

      if (call.contains (QLatin1Char ('/')))
        {
          auto const base = Radio::suggested_portable_base (call, known_prefix_resolver_);
          bool const portable_covered = hidden_portable_query_
            ? hidden_portable_query_ (base)
            : (hidden && hidden_station_query_ && hidden_station_query_ (base));
          if (!base.isEmpty () && base != call && !portable_covered)
            insert (tr ("Hide all %1 (incl. portable)").arg (base), [this, base] {
              Q_EMIT hideStationRequested (base, true);
            });
        }
      insert (tr ("Manage Filters…"), &DisplayText::manageFiltersRequested);
      menu->insertSeparator (before);
    }
  menu->exec (viewport ()->mapToGlobal (point));
  if (menu) menu->deleteLater ();
}

void DisplayText::insertText(QString const& text, QColor bg, QColor fg
                             , QString const& call1, QString const& call2, QTextCursor::MoveOperation location)
{
  insertStyledText (text, {{bg, fg}}, call1, call2, location);
}

void DisplayText::setThemeSpanFormat (QTextCharFormat& characters, Theme::TextStyle const& style)
{
  paint_span (characters, style);
}

void DisplayText::setThemeTextFormat (QTextBlockFormat& block, QTextCharFormat& characters, Theme::TextStyle const& style)
{
  DecodeHighlightingModel::apply_row_format (block, characters, style);
  characters.clearProperty (span_style);
  characters.clearProperty (rule_sender_span);
  characters.clearProperty (custom_span_style);
  auto const saved = Theme::saveTextStyle (style);
  block.setProperty (text_style, saved);
  characters.setProperty (text_style, saved);
}

void DisplayText::insertStyledText (QString const& text, Theme::TextStyle const& style,
                                    QString const& call1, QString const& call2, QTextCursor::MoveOperation location)
{
  insertRow (text, style, nullptr, call1, call2, location);
}

void DisplayText::insertRow (QString const& text, Theme::TextStyle const& style,
                             DecodedRowData const * decoded_row,
                             QString const& call1, QString const& call2, QTextCursor::MoveOperation location)
{
  auto const preserve_view = stickyScrollEnabled () && !following_live_activity_;
  QTextCursor view_anchor;
  int anchor_offset {0};
  if (preserve_view)
    {
      view_anchor = cursorForPosition (QPoint {1, 1});
      anchor_offset = cursorRect (view_anchor).top ();
    }

  auto cursor = textCursor ();
  cursor.movePosition (location);
  auto const is_prepend = location == QTextCursor::Start && cursor.atStart ();
  auto const first_block = cursor.block ();
  auto const * first_data = is_prepend ? DecodedRowData::get (first_block) : nullptr;
  auto const first_row = first_data ? std::optional {*first_data} : std::nullopt;
  auto const first_has_suffix = is_prepend && (first_row || !document ()->isEmpty ());
  auto const first_block_format = first_has_suffix ? first_block.blockFormat () : QTextBlockFormat {};
  auto const first_char_format = first_has_suffix ? first_block.charFormat () : QTextCharFormat {};
  auto block_format = cursor.blockFormat ();
  auto format = cursor.blockCharFormat ();
  format.setFont (char_font_);
  setThemeTextFormat (block_format, format, style);
  if (cursor.position ())
    {
      cursor.insertBlock (block_format, format);
    }
  else
    {
      cursor.setBlockFormat (block_format);
      cursor.setBlockCharFormat (format);
    }

  auto insertion_start = cursor;
  insertion_start.setKeepPositionOnInsert (true);
  int text_index {0};
  auto temp_format = format;
  if (call1.size ())
    {
      auto call_index = text.indexOf (call1);
      if (call_index != -1) // sanity check
        {
          auto pos = highlighted_calls_.find (call1);
          if (pos != highlighted_calls_.end ())
            {
              cursor.insertText(text.left (call_index));
              paint_span (temp_format, pos.value ());
              cursor.insertText(text.mid (call_index, call1.size ()), temp_format);
              text_index = call_index + call1.size ();
            }
        }
    }
  if (call2.size ())
    {
      auto call_index = text.indexOf (call2, text_index);
      if (call_index != -1) // sanity check
        {
          auto pos = highlighted_calls_.find (call2);
          if (pos != highlighted_calls_.end ())
            {
              temp_format = format;
              cursor.insertText(text.mid (text_index, call_index - text_index), format);
              paint_span (temp_format, pos.value ());
              cursor.insertText(text.mid (call_index, call2.size ()), temp_format);
              text_index = call_index + call2.size ();
            }
        }
    }
  cursor.insertText(text.mid (text_index), format);

  auto const assign_row = [] (QTextBlock& block, DecodedRowData const * row) {
    if (row)
      block.setUserData (new DecodedRowData {*row});
    else if (DecodedRowData::get (block))
      block.setUserData (nullptr);
  };
  auto last_block = cursor.block ();
  for (auto block = insertion_start.block (); block.isValid () && block != last_block; block = block.next ())
    assign_row (block, decoded_row);
  // Prepending a complete line splits block 0; restore the displaced row's format and metadata.
  if (first_has_suffix && cursor.atBlockStart ())
    {
      QTextCursor displaced {last_block};
      displaced.setBlockFormat (first_block_format);
      displaced.setBlockCharFormat (first_char_format);
      assign_row (last_block, first_row ? &*first_row : nullptr);
    }
  else
    {
      assign_row (last_block, decoded_row);
    }

  if (decoded_row)
    {
      last_decoded_cursor_ = QTextCursor {last_block};
      last_decoded_cursor_.movePosition (QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
      // Track document trimming without extending into subsequently appended rows.
      last_decoded_cursor_.setKeepPositionOnInsert (true);
    }

  // position so viewport scrolled to left
  cursor.movePosition (QTextCursor::StartOfLine);
  if ((!stickyScrollEnabled () || following_live_activity_) && !decodesFromTop ())
    {
      setTextCursor (cursor);
      ensureCursorVisible ();
    }
  document ()->setMaximumBlockCount (document ()->maximumBlockCount ());
  auto * vertical_scroll_bar = verticalScrollBar ();
  if (preserve_view)
    {
      vertical_scroll_bar->setValue (vertical_scroll_bar->value ()
                                     + cursorRect (view_anchor).top () - anchor_offset);
    }
  if (stickyScrollEnabled ())
    {
      live_scroll_position_ = vertical_scroll_bar->maximum ();
    }
  updateReturnToLiveButton ();
}

void DisplayText::extend_vertical_scrollbar (int min, int max)
{
  if (high_volume_ && m_config && m_config->decodes_from_top ())
    {
      if (max && max != modified_vertical_scrollbar_max_)
        {
          setViewportMargins (0,4,0,0);  // ensure first line is readable
          auto vp_margins = viewportMargins ();
          // add enough to vertical scroll bar range to allow last
          // decode to just scroll of the top of the view port
          max += viewport ()->height () - vp_margins.top () - vp_margins.bottom ();
          modified_vertical_scrollbar_max_ = max;
        }
      verticalScrollBar ()->setRange (min, max);
    }
}

void DisplayText::new_period ()
{
  auto const preserve_view = stickyScrollEnabled () && !following_live_activity_;
  QTextCursor view_anchor;
  int anchor_offset {0};
  if (preserve_view)
    {
      view_anchor = cursorForPosition (QPoint {0, 0});
      anchor_offset = cursorRect (view_anchor).top ();
    }

  if (m_config->decodes_from_top ()) {
    document ()->setMaximumBlockCount (4800);
    document ()->setMaximumBlockCount (5000);
  }
  alertsTimer.stop ();
  disconnect (&alertsTimer, &QTimer::timeout, this, &DisplayText::AudioAlerts);
  if (rowAlertsEnabled (*m_config)) {
      connect (&alertsTimer, &QTimer::timeout, this, &DisplayText::AudioAlerts);
      alertsTimer.setSingleShot (true);
      alertsTimer.start (1000);
  }

  extend_vertical_scrollbar (verticalScrollBar ()->minimum (), verticalScrollBar ()->maximum ());
  if (high_volume_ && m_config && m_config->decodes_from_top () && !vertical_scroll_connection_)
    {
      vertical_scroll_connection_ = connect (verticalScrollBar (), &QScrollBar::rangeChanged
                                             , [this] (int min, int max) {
                                               extend_vertical_scrollbar (min, max );
                                             });
    }
  auto * vertical_scroll_bar = verticalScrollBar ();
  if (stickyScrollEnabled ())
    {
      live_scroll_position_ = vertical_scroll_bar->maximum ();
    }
  if (!stickyScrollEnabled () || following_live_activity_)
    {
      vertical_scroll_bar->setSliderPosition (vertical_scroll_bar->maximum ());
      if (stickyScrollEnabled ())
        {
          live_scroll_position_ = vertical_scroll_bar->value ();
        }
    }
  else
    {
      vertical_scroll_bar->setValue (vertical_scroll_bar->value ()
                                     + cursorRect (view_anchor).top () - anchor_offset);
    }
  updateReturnToLiveButton ();
}

bool DisplayText::isCQRow (DecodedText const& decoded, bool highlight73)
{
  auto const& fields = decoded.fields ();
  if (fields.cq || fields.destination.section (QLatin1Char (' '), 0, 0) == QLatin1String ("QRZ")) return true;
  if (!highlight73) return false;
  auto const& words = decoded.payloadWords ();
  return words.contains (QStringLiteral ("73")) || words.contains (QStringLiteral ("RR73"))
    || !fields.acknowledgedRecipient.isEmpty ();
}

DisplayText::FormattedDecodeRow DisplayText::formatDecodedRow (
  Configuration const * config,
  DecodedText const& decodedText,
  DecodeClassification const& facts,
  LogBook const& logBook,
  FormatDecodeRowOptions const& options)
{
  FormattedDecodeRow result;
  auto const& highlight_items = options.highlight_items ? *options.highlight_items
                                                        : config->decode_highlighting ().items ();
  auto resolve = [&highlight_items] (ResolvedHighlight& colors, highlight_types const& types) {
    colors = DecodeHighlightingModel::resolve_colors (highlight_items, types, colors);
    return colors.type_;
  };
  auto const entity_view = config->include_WAE_entities () ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC;
  int points = options.points;
  auto left_justify_appendage = [config, display_points = options.display_points, &points] (
    QString message, QString const& appendage0) -> QString {
    QString appendage = appendage0;
    if (display_points && (points > 0))
      {
        appendage = QStringLiteral (" ") + QString::number (points);
        if (points < 10) appendage = QStringLiteral (" ") + appendage;
      }
    if (appendage.size ())
      {
        // allow for seconds
        int padding {message.indexOf (QLatin1Char (' ')) > 4 ? 2 : 0};

        // use a nbsp to save the start of appended text so we can find
        // it again later, align appended data at a fixed column if
        // there is space otherwise let it float to the right
        int space_count = 40 + config->align_steps () + padding - message.size ();
        if (space_count > 0)
          {
            message += QString {space_count, QChar {' '}};
          }
        message += QChar::Nbsp + appendage;
      }
    return message;
  };

  auto const& fields = decodedText.fields ();
  auto const& words = decodedText.payloadWords ();
  bool const is_73 = words.contains (QStringLiteral ("73")) || words.contains (QStringLiteral ("RR73"))
    || !fields.acknowledgedRecipient.isEmpty ();
  bool const CQcall = isCQRow (decodedText, config->highlight_73 ());
  result.cq_row = CQcall;
  result.visible_under_cq_only = CQcall || !options.cq_only;

  auto message = decodedText.string ();
  auto const& dxGrid = facts.grid;
  message = message.left (message.indexOf (QChar::Nbsp)).trimmed (); // strip appended info
  QString extra;
  QString state;    // NJ0A -- populated only when GridMap() is enabled; drives
                    // both the entity-name override below and the trailing
                    // state code appended at the end of this function.

  // K (contiguous US), KL (Alaska), KH6 (Hawaii), KH0 (Mariana Is.),
  // KH2 (Guam), KH8 (American Samoa), KP2 (US Virgin Is.), KP4 (Puerto
  // Rico), and KG4 (Guantanamo Bay) are all separate DXCC entities that
  // license under the same K/N/W/A callsign blocks (e.g. a WP3 call
  // resolves to the KP4 entity via lookup() below, same as KP4 itself).
  // cty.dat already exact-matches ordinary stateside KG4-suffix calls back
  // to primary_prefix "K", so primary_prefix "KG4" here only ever means a
  // genuine Guantanamo Bay call. Any of these can genuinely be transmitting
  // from one of the 50 states (e.g. KL7YY portable from Colorado, or KP4
  // portable from Nebraska), so all are eligible for grid-based state
  // mapping, not just plain "K" calls. The remaining K/N/W/A-administered
  // entities (Baker & Howland, Palmyra & Jarvis, Wake, Navassa, Desecheo,
  // Swains, plus the deleted Johnston and Midway) are intentionally
  // omitted: they have no resident ham population, so they're never
  // genuinely "home" to a callsign the way the entities above are --
  // activations are DXpeditions using calls issued for the trip.
  static QStringList const us_family_prefixes {
    "K", "KL", "KH6", "KH0", "KH2", "KH8", "KP2", "KP4", "KG4"};
  // KL and KH6 are the only entities in that set with their own recognized
  // "state" code in grid.dat (Alaska and Hawaii are modelled there like
  // states). If a KL/KH6 call's grid resolves to exactly that code, the
  // call really is where its callsign says -- no entity-name mismatch, even
  // with GridMap() off. The other entities (KH0/KH2/KH8/KP2/KP4) have no
  // such code, since their home territories aren't in grid.dat at all,
  // so any resolved state for one of those always indicates the operator
  // is actually transmitting from the mainland.
  static QHash<QString, QString> const home_state_for_entity {
    {"KL", "AK"}, {"KH6", "HI"}};
  auto const dxRecord = facts.entity.value_or (AD1CCty::Record {});
  bool const usFamilyEntity = us_family_prefixes.contains (dxRecord.dxcc.primary_prefix);

  // entityMismatch answers "does this call's grid contradict its own DXCC
  // entity" independently of GridMap()/GridMapAll(), so the entity-name
  // choice below can be corrected (KL7YY operating from DM78 should not be
  // labelled "Alaska") even when the operator hasn't enabled the separate
  // "show the state code too" feature that state/GridMap() controls.
  QString rawState;
  bool entityMismatch = false;
  if (dxGrid.length () > 0 && usFamilyEntity)
    {
      rawState = logBook.countries ()->findState (dxGrid);
      if (rawState == QLatin1String ("**")) rawState.clear ();
      entityMismatch = !rawState.isEmpty ()
        && rawState != home_state_for_entity.value (dxRecord.dxcc.primary_prefix);
    }
  if (dxGrid.length () > 0 && usFamilyEntity && config->GridMap ())
    {
      if (CQcall || is_73 || config->GridMapAll ())
        {
          state = rawState;
        }
    }
  //NJ0A

  if (options.have_fspread)
    {
      extra += QString {"%1"}.arg (options.fspread, 5, 'f', options.fspread < 0.95 ? 3 : 2) + QChar {' '};
    }
  auto const& annotations = decodedText.annotations ();
  if (!annotations.suffix.isEmpty () && (annotations.ap || annotations.q >= 0)
      && message.endsWith (annotations.suffix))
    {
      extra += annotations.suffix + QChar {' '};
      message.chop (annotations.suffix.size ());
      message = message.trimmed ();
    }
  auto const payload_start = decodedText.payloadOffset ();
  auto const payload_end = std::min (message.size (), payload_start + decodedText.payload ().size ());
  auto const spec_op = options.special_activity.value_or (config->special_op_id ());
  result.field_highlighting = CQcall
    || (options.mode == QLatin1String ("FT4") && config->highlight_73 () && config->NCCC_Sprint ()
        && (SpecOp::NA_VHF == spec_op) && fields.exchange == QLatin1String ("R"));

  if (result.field_highlighting)
    {
      if (options.display_dxcc_entity)
        {
          if ((facts.worked || options.allow_unknown_worked) && facts.entity)
            {
              auto const& looked_up = *facts.entity;
              if (facts.workedOnBand && facts.workedOnBand->call)
                {
                  points = 0;
                  result.worked_points_zero = true;
                }
              message = message.trimmed ();
              auto const top_highlight = resolve (result.colors, facts.highlights);
              switch (top_highlight)
                {
                case Highlight::Continent:
                case Highlight::ContinentBand:
                  extra += AD1CCty::continent (looked_up.continent);
                  break;
                case Highlight::CQZone:
                case Highlight::CQZoneBand:
                  extra += QString {"CQ Zone %1"}.arg (looked_up.CQ_zone);
                  break;
                case Highlight::ITUZone:
                case Highlight::ITUZoneBand:
                  extra += QString {"ITU Zone %1"}.arg (looked_up.ITU_zone);
                  break;
                default:
                  if (options.principal_prefix)
                    {
                      extra += looked_up.identity (entity_view).primary_prefix;
                    }
                  else if (!state.isEmpty () || entityMismatch)
                    {
                      // A grid-derived U.S. state overrides the callsign's own DXCC
                      // entity name here: KL7YY operating from DM78 should be shown
                      // with "U.S.A." (matching the state that follows when GridMap()
                      // is on), not "Alaska" -- the entity his callsign happens to be
                      // licensed under, not where he's actually transmitting from.
                      // entityMismatch catches this even with GridMap() off (no state
                      // code follows, but the entity name itself still shouldn't lie);
                      // state alone catches it whenever GridMap() is on, including the
                      // case where the call genuinely is in its home entity (KL7UW
                      // really in Alaska still reads "U.S.A. AK", not "Alaska AK").
                      // Worked-before/DXCC credit above is unaffected; this only
                      // changes what's shown.
                      extra += QStringLiteral ("U.S.A.");
                    }
                  else
                    {
                      extra += looked_up.display_name (entity_view);
                    }
                }
              if (!(((points == 0) || (points == -1)) && options.display_points))
                {
                  message = left_justify_appendage (message, extra);
                }
            }
        }
      else
        {
          message = left_justify_appendage (message, extra);
          highlight_types types {Highlight::CQ};
          if (std::find (facts.highlights.begin (), facts.highlights.end (), Highlight::LotW)
              != facts.highlights.end ())
            {
              types.push_back (Highlight::LotW);
            }
          resolve (result.colors, types);
        }
    }
  else
    {
      if (config->show_country_names ())
        {
          auto const& looked_up = dxRecord;
          if (options.principal_prefix)
            {
              extra += looked_up.identity (entity_view).primary_prefix;
            }
          else if (!state.isEmpty () || entityMismatch)
            {
              // Same reasoning as the CQ-line case above: a grid-derived
              // U.S. state overrides the callsign's own DXCC entity name.
              extra += QStringLiteral ("U.S.A.");
            }
          else
            {
              extra += looked_up.display_name (entity_view);
            }
          message = left_justify_appendage (message, extra);
        }
      else
        {
          message = left_justify_appendage (message, extra);
        }
    }

  if (!options.my_call.isEmpty () && !fields.hasMalformedCalls)
    {
      auto const baseCall = Radio::base_callsign (options.my_call);
      auto const matchesOwnCall = [&myCall = options.my_call, &baseCall] (QString const& call) {
        return call == myCall || call == baseCall;
      };
      if (matchesOwnCall (fields.destination) || matchesOwnCall (fields.acknowledgedRecipient))
        {
          resolve (result.colors, {Highlight::MyCall});
          result.addressed_to_us = true;
        }
      else if (matchesOwnCall (fields.sender))
        {
          resolve (result.colors, {Highlight::Tx});
          result.sent_by_us = true;
        }
    }

  if (config->GridMap () && !options.display_points)
    {
      message = left_justify_appendage (message, state);    //NJ0A
    }

  // display distance and azimuth
  if (options.distance.length () > 0)
    {
      if (config->align ())
        {
          if (!options.display_dxcc_entity)
            {
              message = left_justify_appendage (message, QStringLiteral ("[") + options.distance + QStringLiteral ("]"));
            }
          else
            {
              QString const space = QStringLiteral (" ");
              if (options.principal_prefix)
                {
                  if (message.length () < (49 + config->align_steps () + config->align_steps2 ()))
                    {
                      message = left_justify_appendage (
                        (message + space.repeated (30)).left (48 + config->align_steps () + config->align_steps2 ()),
                        QStringLiteral ("[") + options.distance + QStringLiteral ("]"));
                    }
                  else
                    {
                      message = left_justify_appendage (message, QStringLiteral (" [") + options.distance + QStringLiteral ("]"));
                    }
                }
              else
                {
                  if (message.length () < 59 + config->align_steps () + config->align_steps2 ())
                    {
                      message = left_justify_appendage (
                        (message + space.repeated (40)).left (59 + config->align_steps () + config->align_steps2 ()),
                        QStringLiteral ("[") + options.distance + QStringLiteral ("]"));
                    }
                  else
                    {
                      message = left_justify_appendage (message, QStringLiteral ("[") + options.distance + QStringLiteral ("]"));
                    }
                }
            }
        }
      else
        {
          message = left_justify_appendage (message, QStringLiteral ("[") + options.distance + QStringLiteral ("]"));
        }
    }

  message = message.trimmed ();
  result.text = message;
  auto const appendage = message.indexOf (QChar::Nbsp);
  result.payload_end = std::min (payload_end, appendage >= 0 ? appendage : message.size ());
  result.payload_start = std::min (payload_start, result.payload_end);
  return result;
}

DisplayText::DecodeAlertPreview DisplayText::previewDecodeAlerts (DecodeRules::BuiltinRuleSettings const& settings,
                                                                   DecodedText const& decodedText,
                                                                   DecodeClassification const& classification,
                                                                   std::initializer_list<FormattedDecodeRow const *> panes,
                                                                   bool displayDXCCEntity, bool muted,
                                                                   bool muteMyCall)
{
  DecodeAlertPreview result;
  AlertMask eligible {};
  for (auto const * pane : panes)
    if (pane) eligible |= eligibleRowAlerts (settings, decodedText, classification, *pane, displayDXCCEntity, muted, muteMyCall);
  AlertMask coalesced {};
  for (auto const& alert : row_alerts)
    {
      auto const bit = alertBit (alert.type);
      if (!(eligible & bit)) continue;
      auto const name = DecodeHighlightingModel::highlight_name (alert.type);
      if (coalesced & bit) result.coalesced << name;
      else
        {
          result.queued << name;
          coalesced |= alert.coalesces;
        }
    }
  return result;
}

bool DisplayText::displayDecodedText(DecodedText const& decodedText, QString const& myCall,
                                     QString const& mode,
                                     bool displayDXCCEntity, LogBook const& logBook,
                                     QString const& currentBand, bool ppfx, bool bCQonly,
                                     bool haveFSpread, float fSpread, bool bDisplayPoints,
                                     int points, QString distance, bool alertsMuted,
                                     DecodeClassification const * classification, bool showRow,
                                     StateColors const& customRowColors, bool queueAlerts,
                                     std::function<void()> const& beforeRow, bool muteMyCall)
{
  auto const ownClassification = classification ? DecodeClassification {}
    : classifyDecode (decodedText, mode, currentBand, logBook, &m_config->lotw_users ());
  auto const& facts = classification ? *classification : ownClassification;
  m_points = points;
  m_bDisplayPoints = bDisplayPoints;
  m_bPrincipalPrefix = ppfx;
  FormatDecodeRowOptions options;
  options.my_call = myCall;
  options.mode = mode;
  options.display_dxcc_entity = displayDXCCEntity;
  options.principal_prefix = ppfx;
  options.cq_only = bCQonly;
  options.have_fspread = haveFSpread;
  options.fspread = fSpread;
  options.display_points = bDisplayPoints;
  options.points = points;
  options.distance = distance;
  auto const formatted = formatDecodedRow (m_config, decodedText, facts, logBook, options);
  if (queueAlerts && m_config->alert_Enabled ())
    {
      auto const eligible = eligibleRowAlerts (m_config->builtin_decode_rules (), decodedText, facts, formatted,
                                               displayDXCCEntity, alertsMuted, muteMyCall);
      if (eligible)
        for (auto const& alert : row_alerts)
          if (eligible & alertBit (alert.type)) *alert.pending = true;
    }
  if (!formatted.visible_under_cq_only) return false;
  if (formatted.worked_points_zero) m_points = 0;

  // MSK144 starts the alert timer from its fast decoder.
  if (queueAlerts && mode == QLatin1String ("MSK144") && rowAlertsEnabled (*m_config, false))
    {
      alertsTimer.stop ();
      disconnect (&alertsTimer, &QTimer::timeout, this, &DisplayText::AudioAlerts);
      connect (&alertsTimer, &QTimer::timeout, this, &DisplayText::AudioAlerts);
      alertsTimer.setSingleShot (true);
      alertsTimer.start (1000);
    }

  if (!showRow) return false;
  if (beforeRow) beforeRow ();
  DecodedRowData const row {formatted, decodedText, facts, mode};
  insertRow (formatted.text,
             DecodeHighlightingModel::compose_row_style (formatted.colors, customRowColors.background, customRowColors.foreground),
             &row,
             decodedText.call (), facts.sender);
  return true;
}

void DisplayText::displayTransmittedText(QString text, QString modeTx, qint32 txFreq,
                                         bool bFastMode, double TRperiod,bool bSuperfox)
{
    QString t1=" @  ";
    if(modeTx=="FT4") t1=" +  ";
    if(modeTx.contains("FT8")) t1=" ~  ";
    if(modeTx=="JT4") t1=" $  ";
    if(modeTx=="Q65") t1=" :  ";
    if(modeTx=="JT65") t1=" #  ";
    if(modeTx=="MSK144") t1=" &  ";
    if(modeTx=="FST4") t1=" `  ";
    QString t2;
    t2 = t2.asprintf("%4d",txFreq);
    QString t;
    if(bFastMode or modeTx=="FT8" or modeTx=="FT4" or (TRperiod<60) or
       (modeTx=="Q65" and TRperiod==60)) {
      t = QDateTime::currentDateTimeUtc().toString("hhmmss") + \
        "  Tx      " + t2 + t1 + text;
    } else if(modeTx.mid(0,6)=="FT8fox") {
      t = QDateTime::currentDateTimeUtc().toString("hhmmss") + \
        " Tx" + modeTx.mid(7) + " " + text;
    } else {
      t = QDateTime::currentDateTimeUtc().toString("hhmm") + \
        "  Tx      " + t2 + t1 + text;
    }
    ResolvedHighlight colors {Highlight::CQ, {}, {}};
    highlight_types types {Highlight::Tx};
    set_colours (m_config, colors, types);
    auto const style = DecodeHighlightingModel::presentation (colors);
    if(bSuperfox and t.contains(";")) {
      int i0=t.indexOf(";");
      int i1=t.indexOf("<");
      int i2=t.indexOf(">");
      QString foxcall=t.mid(i1+1,i2-i1-1);
      t2=t.left(i0).replace(" RR73", " " + foxcall + " RR73");
      QString t3=t.left(24) + t.mid(i0+2,-1).remove("<").remove(">");
      insertStyledText (t2, style);
      insertStyledText (t3, style);
    } else {
      insertStyledText (t, style);
    }
}

void DisplayText::displayQSY(QString text)
{
  QString t = QDateTime::currentDateTimeUtc().toString("hhmmss") + "            " + text;
  insertStyledText (t, {{}, Theme::Text::Qsy});
}

void DisplayText::displayHoundToBeCalled(QString t, bool bAtTop, QColor bg, QColor fg)
{
  if (bAtTop)  t = t + "\n"; // need a newline when insertion at top
  insertText(t, bg, fg, "", "", bAtTop ? QTextCursor::Start : QTextCursor::End);
}

void DisplayText::setHighlightedHoundText(QString t) {
  ResolvedHighlight colors {Highlight::CQ, {}, {}};
  highlight_types types{Highlight::Call};
  set_colours (m_config, colors, types);
  auto const style = DecodeHighlightingModel::presentation (colors, Theme::Text::Hound);
  // t is multiple lines of text, each line is a hound calling
  // iterate through each line and highlight the callsign
  auto lines = t.split(QChar('\n'), SkipEmptyParts);
  clear();
  foreach (auto line, lines)
  {
    auto fields = line.split(QChar(' '), SkipEmptyParts);
    insertStyledText (line, style, fields.first ());
  }
}

namespace
{
  void update_selection (QTextCursor& cursor, Theme::TextStyle const& style, bool authored_sender = false)
  {
    QTextCharFormat format;
    // mergeCharFormat keeps omitted brushes. Explicit callsign colors replace the span over the row.
    if (!authored_sender && !style.role && !style.authored.background.isValid ())
      format.setBackground (Qt::NoBrush);
    paint_span (format, style, authored_sender);
    format.setProperty (rule_sender_span, authored_sender);
    cursor.mergeCharFormat (format);
  }

  void update_period_selection (QTextCursor cursor, Theme::TextStyle const& style)
  {
    auto const start = cursor.selectionStart ();
    auto const end = cursor.selectionEnd ();
    auto const block = cursor.document ()->findBlock (start);
    struct SenderSpan {int start, end; QVariant style;};
    QVector<SenderSpan> authored_spans;
    for (auto i = block.begin (); !i.atEnd (); ++i)
      {
        auto const fragment = i.fragment ();
        if (fragment.position () >= end) break;
        auto const fragment_end = fragment.position () + fragment.length ();
        if (fragment_end <= start) continue;
        auto const format = fragment.charFormat ();
        if (format.property (rule_sender_span).toBool ())
          authored_spans.append ({std::max (start, fragment.position ()), std::min (end, fragment_end),
                                  format.property (custom_span_style)});
      }
    // A sender may supply only one channel, so refresh the built-in layer underneath it.
    update_selection (cursor, style);
    for (auto const& span : authored_spans)
      {
        cursor.setPosition (span.start);
        cursor.setPosition (span.end, QTextCursor::KeepAnchor);
        update_selection (cursor, Theme::readTextStyle (span.style), true);
      }
  }

  void reset_selection (QTextCursor& cursor)
  {
    // restore previous text format, we rely on the text
    // char format at he start of the selection being the
    // old one which should be the case
    auto c2 = cursor;
    c2.setPosition (c2.selectionStart ());
    cursor.setCharFormat (c2.charFormat ());
  }
}

namespace
{
  QString get_timestamp (QTextCursor& cursor)
  {
    QString timestamp;
    if (cursor.movePosition (QTextCursor::PreviousCharacter)
        && cursor.movePosition (QTextCursor::StartOfLine)
        && cursor.movePosition (QTextCursor::EndOfWord, QTextCursor::KeepAnchor)
        && cursor.hasSelection ())
      {
        timestamp = cursor.selectedText ();
        cursor.movePosition (QTextCursor::StartOfLine);
      }
    return timestamp;
  }
}

namespace
{
  bool is_callsign_character (QChar c)
  {
    return (c >= QChar {'A'} && c <= QChar {'Z'})
        || (c >= QChar {'a'} && c <= QChar {'z'})
        || (c >= QChar {'0'} && c <= QChar {'9'})
        || c == '/' || c == '<' || c == '>';
  }

  bool is_callsign_text (QString const& text)
  {
    return !text.isEmpty () && text.size () <= 32
        && std::all_of (text.cbegin (), text.cend (), is_callsign_character);
  }

  bool is_decode_phrase (QString const& text)
  {
    if (text.size () > 37 || !text.contains (' ') || text.startsWith (' ') || text.endsWith (' '))
      return false;

    return std::all_of (text.cbegin (), text.cend (), [] (QChar c) {
      return is_callsign_character (c) || c == ' ' || c == '+' || c == '-' || c == '.';
    });
  }

  QTextCursor find_callsign (QTextDocument const& document, QString const& callsign, QTextCursor cursor)
  {
    auto const continues_callsign = [] (QChar c) {
      return c.isLetterOrNumber () || c == QLatin1Char {'/'};
    };
    while (!(cursor = document.find (callsign, cursor)).isNull ())
      {
        auto start = cursor.selectionStart ();
        auto end = cursor.selectionEnd ();
        auto before = document.characterAt (start - 1);
        auto after = document.characterAt (end);
        if (before == QLatin1Char {'<'})
          {
            --start;
            before = document.characterAt (start - 1);
          }
        if (after == QLatin1Char {'>'})
          {
            ++end;
            after = document.characterAt (end);
          }
        if (continues_callsign (before) || continues_callsign (after))
          {
            continue;
          }
        if (start != cursor.selectionStart () || end != cursor.selectionEnd ())
          {
            cursor.setPosition (start);
            cursor.setPosition (end, QTextCursor::KeepAnchor);
          }
        return cursor;
      }
    return cursor;
  }

  bool has_highlight (Theme::TextStyle const& style)
  {
    return style.role || style.authored.background.isValid () || style.authored.foreground.isValid ();
  }

  int constexpr max_highlighted_calls {5000};
}

void DisplayText::highlight_callsign (QString const& callsign, StateColors const& colors, bool last_period_only)
{
  highlightCall (callsign, {colors}, last_period_only);
}

void DisplayText::highlight_callsign (QString const& callsign, Theme::Text role, bool last_period_only)
{
  highlightCall (callsign, {{}, role}, last_period_only);
}

void DisplayText::highlight_displayed_callsign (QString const& callsign, Theme::Text role)
{
  if (callsign == QLatin1String {"0"} || !is_callsign_text (callsign)) return;
  highlightDisplayedText (callsign, {{}, role}, false);
}

void DisplayText::highlight_callsign (QString const& callsign, QColor const& bg,
                                      QColor const& fg, bool last_period_only)
{
  if (is_decode_phrase (callsign))
    highlightDisplayedText (callsign, {{bg, fg}}, last_period_only);
  else
    highlightCall (callsign, {{bg, fg}}, last_period_only);
}

void DisplayText::highlightCall (QString const& callsign, Theme::TextStyle const& style, bool last_period_only)
{
  if (callsign == "CLEARALL!")
    {
      highlighted_calls_.clear ();
      return;
    }
  if (callsign == "0" || !is_callsign_text (callsign))
    {
      return;
    }

  if (!last_period_only)
    {
      auto const key = callsign.toUpper ();
      if (has_highlight (style))
        {
          if (highlighted_calls_.size () >= max_highlighted_calls && !highlighted_calls_.contains (key))
            {
              return;
            }
          highlighted_calls_.insert (key, style);
        }
      else
        {
          highlighted_calls_.remove (key);
        }
    }
  highlightDisplayedText (callsign, style, last_period_only);
}

void DisplayText::highlightDisplayedText (QString const& target, Theme::TextStyle const& style, bool last_period_only)
{
  bool const apply_highlight = has_highlight (style);
  QTextCharFormat old_format {currentCharFormat ()};
  QTextCursor cursor {document ()};
  if (last_period_only)
    {
      cursor.movePosition (QTextCursor::End);
      QTextCursor period_start {cursor};
      QTextCursor prior {cursor};
      auto period_timestamp = get_timestamp (period_start);
      while (period_timestamp.size () && period_timestamp == get_timestamp (prior))
        {
          period_start = prior;
        }
      cursor = period_start;
    }
  while (!(cursor = find_callsign (*document (), target, cursor)).isNull ())
    {
      if (apply_highlight)
        {
          if (last_period_only && style.role)
            update_period_selection (cursor, style);
          else
            update_selection (cursor, style);
        }
      else
        {
          reset_selection (cursor);
        }
    }
  setCurrentCharFormat (old_format);
}

void DisplayText::refreshThemeColors ()
{
  auto const vertical = verticalScrollBar ()->value ();
  auto const horizontal = horizontalScrollBar ()->value ();
  auto const selection = textCursor ();
  QTextCursor cursor {document ()};
  cursor.beginEditBlock ();
  for (auto block = document ()->begin (); block.isValid (); block = block.next ())
    {
      auto block_format = block.blockFormat ();
      if (block_format.hasProperty (text_style))
        {
          cursor.setPosition (block.position ());
          auto format = block.charFormat ();
          setThemeTextFormat (block_format, format, Theme::readTextStyle (block_format.property (text_style)));
          cursor.setBlockFormat (block_format);
          cursor.setBlockCharFormat (format);
        }

      // Editing a format can merge adjacent fragments and invalidate the iterator.
      struct Fragment {int position, length; QTextCharFormat format;};
      std::vector<Fragment> fragments;
      for (auto it = block.begin (); !it.atEnd (); ++it)
        {
          auto const fragment = it.fragment ();
          auto const format = fragment.charFormat ();
          if (format.hasProperty (text_style) || format.hasProperty (span_style) || format.hasProperty (custom_span_style))
            fragments.push_back ({fragment.position (), fragment.length (), format});
        }
      for (auto& fragment : fragments)
        {
          auto& format = fragment.format;
          auto const span = format.property (span_style);
          auto const custom_span = format.property (custom_span_style);
          auto const authored_sender = format.property (rule_sender_span).toBool ();
          auto const row = format.hasProperty (text_style) ? format.property (text_style) : block_format.property (text_style);
          QTextBlockFormat unused;
          setThemeTextFormat (unused, format, Theme::readTextStyle (row));
          if (span.isValid ()) paint_span (format, Theme::readTextStyle (span), false);
          // A later explicit callsign override can leave inactive properties after mergeCharFormat.
          if (authored_sender)
            {
              paint_span (format, Theme::readTextStyle (custom_span), true);
              format.setProperty (rule_sender_span, true);
            }
          cursor.setPosition (fragment.position);
          cursor.setPosition (fragment.position + fragment.length, QTextCursor::KeepAnchor);
          cursor.setCharFormat (format);
        }
    }
  cursor.endEditBlock ();
  setTextCursor (selection);
  verticalScrollBar ()->setValue (vertical);
  horizontalScrollBar ()->setValue (horizontal);
  updateReturnToLiveButton ();
}

QVector<int> DisplayText::message_positions_in_line (QString const& displayed, int payload_start, int payload_end,
                                                     QString const& message)
{
  return DecodeHighlightingModel::message_positions_in_line (displayed, payload_start, payload_end, message);
}

QVector<int> DisplayText::decoded_message_positions (QString const& message) const
{
  if (message.isEmpty () || !last_decoded_cursor_.hasSelection ()) return {};
  auto const block = document ()->findBlock (last_decoded_cursor_.selectionEnd () - 1);
  auto const * row = DecodedRowData::get (block);
  if (!row) return {};

  auto const block_start = block.position ();
  auto message_positions = message_positions_in_line (block.text (), row->payload_start, row->payload_end, message);
  for (auto& position : message_positions) position += block_start;
  return message_positions;
}

void DisplayText::highlight_decoded_span (QVector<int> const& positions, int start, int length,
                                         Theme::TextStyle const& style, bool authored_sender)
{
  QTextCursor cursor {document ()};
  if (DecodeHighlightingModel::select_message_span (cursor, positions, start, length))
    update_selection (cursor, style, authored_sender);
}

void DisplayText::highlight_decoded_matches (QString const& message,
                                             QList<HighlightingRules::HighlightMatch> const& matches)
{
  auto const positions = decoded_message_positions (message);
  for (auto const& match : matches)
    {
      if (match.color_ == HighlightingRules::Color::None) continue;
      auto const role = match.color_ == HighlightingRules::Color::Orange
        ? Theme::Text::Match : Theme::Text::GridMatch;
      highlight_decoded_span (positions, match.start_, match.length_, {{}, role});
    }
}

void DisplayText::highlight_decoded_sender (QString const& message, int start, int length,
                                            QColor const& background, QColor const& foreground)
{
  if (!background.isValid () && !foreground.isValid ()) return;
  highlight_decoded_span (decoded_message_positions (message), start, length,
                          {{background, foreground}}, true);
}

void DisplayText::AudioAlerts()
{
  if (!m_config->alert_Enabled ()) return;
  static std::size_t start_index {};
  // Both panes share the pending row alerts. A personal WAV may outlast the usual pause.
  static QPointer<QSoundEffect> playing;
  if (playing && playing->isPlaying ())
    {
      alertsTimer.start (100);
      return;
    }
  AlertMask pending {};
  for (auto const& alert : row_alerts)
    if (*alert.pending) pending |= alertBit (alert.type);

  for (auto index = start_index; index < row_alerts.size (); ++index)
    {
      auto const& alert = row_alerts[index];
      auto const bit = alertBit (alert.type);
      if (!(pending & bit) || (pending & alert.blocked_by)) continue;

      playing = playAlertSound (m_config->alert_sound_file (QLatin1String (alert.file)), this,
                                m_config->alert_audio_output ());
      for (auto const& entry : row_alerts)
        if ((bit | alert.coalesces) & alertBit (entry.type)) *entry.pending = false;
      alertsTimer.start (alert.delay_ms);
      if (alert.type != Highlight::CQ) start_index = index + 1;
      return;
    }

  alertsTimer.stop ();
  alertsTimer.start (1250);
  start_index = 0;
}
