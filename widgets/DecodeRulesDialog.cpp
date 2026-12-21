#include "widgets/DecodeRulesDialog.hpp"

#include <algorithm>
#include <utility>

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFormLayout>
#include <QFontDatabase>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMetaEnum>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTextBlockFormat>
#include <QTextBrowser>
#include <QTextCursor>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include "DecodeContextBuilder.hpp"
#include "DecodeOperatingContext.hpp"
#include "Decoder/decodedtext.h"
#include "Radio.hpp"
#include "models/Bands.hpp"
#include "models/Modes.hpp"
#include "widgets/MessageBox.hpp"
#include "widgets/Theme.hpp"

namespace
{
  using namespace DecodeRules;
  using Kind = Expression::Kind;
  using Action = PolicyActionKind;
  using Criterion = HistoryQuery::Criterion;
  using Dimension = HistoryQuery::Dimension;
  using Scope = ScopeSelector::Kind;

  enum RuleView { AllRules, Highlights, Alerts, Filters };
  enum class Section { CallLists, StationStatus, Locations, Classifications };
  using Highlight = DecodeHighlightingModel::Highlight;

  enum RuleListRole
  {
    RoleRuleIndex = Qt::UserRole,
    RoleBuiltinIndex = Qt::UserRole + 1,
    RoleRuleId = Qt::UserRole + 2,
    RoleSectionHeader = Qt::UserRole + 3,
    RoleTitle = Qt::UserRole + 4,
    RoleBadges = Qt::UserRole + 5,
    RoleHasSwatch = Qt::UserRole + 6,
    RoleSwatchActive = Qt::UserRole + 7,
    RoleSwatchBg = Qt::UserRole + 8,
    RoleSwatchFg = Qt::UserRole + 9,
    RoleColorIndex = Qt::UserRole + 10,
    RoleRuleEnabled = Qt::UserRole + 11,
  };

  struct ContinentEntry
  {
    char const * code;
    char const * label;
  };

  constexpr ContinentEntry continent_entries[] = {
    {"EU", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Europe (EU)")},
    {"AS", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Asia (AS)")},
    {"NA", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "North America (NA)")},
    {"SA", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "South America (SA)")},
    {"AF", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Africa (AF)")},
    {"OC", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Oceania (OC)")},
    {"AN", QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Antarctica (AN)")},
  };

  class PasteListEdit final : public QPlainTextEdit
  {
  public:
    enum class SplitMode { Keywords, Tokens };

    PasteListEdit (QStringList initial, SplitMode mode, QWidget * parent, bool uppercase = true)
      : QPlainTextEdit {initial.join (QLatin1Char ('\n')), parent}
      , mode_ {mode}
      , uppercase_ {uppercase}
      , original_ {mode == SplitMode::Keywords ? std::move (initial) : QStringList {}}
    {
      setTabChangesFocus (true);
    }

    QStringList entries () const
    {
      QStringList result;
      static QRegularExpression const keyword_sep {QStringLiteral (R"([,\t])")};
      static QRegularExpression const token_sep {QStringLiteral (R"([,\s]+)")};
      for (auto const& line : toPlainText ().split (QLatin1Char ('\n'), Qt::SkipEmptyParts))
        {
          // Preserve untouched legacy keyword entries that may contain literal spaces or commas.
          if (mode_ == SplitMode::Keywords && original_.contains (line))
            {
              result << line;
              continue;
            }
          for (auto const& part : line.split (mode_ == SplitMode::Keywords ? keyword_sep : token_sep, Qt::SkipEmptyParts))
            {
              auto entry = part.trimmed ();
              if (uppercase_) entry = entry.toUpper ();
              if (!entry.isEmpty ()) result << entry;
            }
        }
      return result;
    }

  protected:
    void focusOutEvent (QFocusEvent * event) override
    {
      QPlainTextEdit::focusOutEvent (event);
      auto const normalized = entries ().join (QLatin1Char ('\n'));
      if (normalized == toPlainText ()) return;
      // The model already has these entries. Hiding this row can transfer focus after selection changed.
      QSignalBlocker const blocker {this};
      QTextCursor cursor {document ()};
      cursor.select (QTextCursor::Document);
      cursor.insertText (normalized);
    }

  private:
    SplitMode mode_;
    bool uppercase_;
    QStringList original_;
  };

  class RuleListEditor final : public QWidget
  {
  public:
    RuleListEditor (QString const& label_text, QStringList initial, PasteListEdit::SplitMode mode,
                    QWidget * parent, bool uppercase = true, int min_height = 70, int max_height = 125)
      : QWidget {parent}
      , edit_ {new PasteListEdit {std::move (initial), mode, this, uppercase}}
      , count_ {new QLabel {this}}
    {
      auto * layout = new QVBoxLayout {this};
      layout->setContentsMargins (0, 0, 0, 0);
      layout->setSpacing (3);
      if (!label_text.isEmpty ())
        {
          auto * header = new QHBoxLayout;
          header->setContentsMargins (0, 0, 0, 0);
          auto * label = new QLabel {label_text, this};
          label->setBuddy (edit_);
          label->setWordWrap (true);
          header->addWidget (label, 1);
          header->addWidget (count_);
          layout->addLayout (header);
        }
      edit_->setMinimumHeight (min_height);
      edit_->setMaximumHeight (max_height);
      layout->addWidget (edit_);
      if (label_text.isEmpty ())
        {
          count_->setAlignment (Qt::AlignRight);
          layout->addWidget (count_);
        }
      update_count (edit_->entries ().size ());
      connect (edit_, &QPlainTextEdit::textChanged, this, [this] {
        auto const current = edit_->entries ();
        update_count (current.size ());
        if (on_changed) on_changed (current);
      });
    }

    PasteListEdit * edit () const { return edit_; }
    QLabel * count_label () const { return count_; }
    QStringList entries () const { return edit_->entries (); }

    std::function<void (QStringList const&)> on_changed;

  private:
    void update_count (int count)
    {
      count_->setText (count == 1 ? DecodeRulesDialog::tr ("1 entry")
                                  : DecodeRulesDialog::tr ("%1 entries").arg (count));
    }

    PasteListEdit * edit_;
    QLabel * count_;
  };

  struct ParsedWantedList
  {
    bool structured {true};
    QStringList calls_and_directions;
    QStringList prefixes;
    QStringList exclusions;
  };

  bool valid_wanted_prefix (QString const& token)
  {
    static QRegularExpression const re {QStringLiteral (R"(^(?:[A-Z0-9]{1,3}|[A-Z0-9]\*)$)")};
    return re.match (token).hasMatch ();
  }

  bool valid_wanted_exclusion (QString const& token)
  {
    static QRegularExpression const re {QStringLiteral (R"(^[A-Z0-9]{2,3}$)")};
    return re.match (token).hasMatch ();
  }

  ParsedWantedList parse_wanted_list (QString const& raw)
  {
    ParsedWantedList result;
    auto const trimmed = raw.trimmed ();
    if (trimmed.isEmpty ()) return result;

    auto append_unique = [] (QStringList& target, QString const& value) {
      if (!value.isEmpty () && !target.contains (value)) target << value;
    };

    int pos = 0;
    int const len = raw.size ();
    while (pos < len)
      {
        while (pos < len && raw.at (pos).isSpace ()) ++pos;
        if (pos >= len) break;
        auto const ch = raw.at (pos);
        if (ch == QLatin1Char (',') || ch == QLatin1Char (';'))
          {
            ++pos;
            continue;
          }
        if (ch == QLatin1Char ('!'))
          {
            int next = raw.indexOf (QLatin1Char ('!'), pos + 1);
            if (next < 0)
              {
                result.structured = false;
                return result;
              }
            while (next >= 0)
              {
                auto const excl = raw.mid (pos + 1, next - pos - 1).trimmed ().toUpper ();
                if (!valid_wanted_exclusion (excl))
                  {
                    result.structured = false;
                    return result;
                  }
                append_unique (result.exclusions, excl);
                pos = next + 1;
                if (pos < len && raw.at (pos) != QLatin1Char (',') && raw.at (pos) != QLatin1Char (';') && !raw.at (pos).isSpace ())
                  {
                    next = raw.indexOf (QLatin1Char ('!'), pos);
                    if (next < 0)
                      {
                        result.structured = false;
                        return result;
                      }
                    // Continue parsing chained exclusions like !KH6!KL!KP!
                    pos -= 1;
                    continue;
                  }
                break;
              }
            continue;
          }
        int end = pos;
        while (end < len && raw.at (end) != QLatin1Char (',') && raw.at (end) != QLatin1Char (';') && raw.at (end) != QLatin1Char ('!'))
          ++end;
        auto const token = raw.mid (pos, end - pos).trimmed ().toUpper ();
        if (token.isEmpty () || token.contains (QRegularExpression {QStringLiteral (R"(\s)")}))
          {
            result.structured = false;
            return result;
          }
        if (end < len && raw.at (end) == QLatin1Char (';'))
          {
            if (!valid_wanted_prefix (token))
              {
                result.structured = false;
                return result;
              }
            append_unique (result.prefixes, token);
            pos = end + 1;
          }
        else if (end < len && raw.at (end) == QLatin1Char (','))
          {
            if (token.contains (QLatin1Char ('*')))
              {
                result.structured = false;
                return result;
              }
            append_unique (result.calls_and_directions, token);
            pos = end + 1;
          }
        else if (end == len)
          {
            // A lone directional CQ token (e.g. POTA) needs no trailing comma.
            if (token.contains (QLatin1Char ('*')))
              {
                result.structured = false;
                return result;
              }
            append_unique (result.calls_and_directions, token);
            pos = end;
          }
        else
          {
            result.structured = false;
            return result;
          }
      }
    return result;
  }

  QString serialize_wanted_list (ParsedWantedList const& parsed)
  {
    QString out;
    QStringList seen_calls;
    for (auto const& raw : parsed.calls_and_directions)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen_calls.contains (entry)) continue;
        seen_calls << entry;
        out += entry + QLatin1Char (',');
      }
    QStringList seen_prefixes;
    for (auto const& raw : parsed.prefixes)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen_prefixes.contains (entry)) continue;
        seen_prefixes << entry;
        out += entry + QLatin1Char (';');
      }
    QStringList seen_exclusions;
    for (auto const& raw : parsed.exclusions)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen_exclusions.contains (entry)) continue;
        seen_exclusions << entry;
      }
    if (!seen_exclusions.isEmpty ())
      out += QLatin1Char ('!') + seen_exclusions.join (QLatin1Char ('!')) + QLatin1Char ('!');
    return out;
  }

  QString wanted_list_error (ParsedWantedList const& list)
  {
    static QRegularExpression const reserved {QStringLiteral ("[*!;]")};
    for (auto const& call : list.calls_and_directions)
      if (call.contains (reserved))
        return DecodeRulesDialog::tr ("Remove *, ! and ; from callsigns, grids and directional CQs. Enter prefixes separately.");
    for (auto const& prefix : list.prefixes)
      if (!valid_wanted_prefix (prefix))
        return DecodeRulesDialog::tr ("Use 1–3 letters or digits per prefix, or a single letter or digit followed by * (e.g. K*).");
    for (auto const& exclusion : list.exclusions)
      if (!valid_wanted_exclusion (exclusion))
        return DecodeRulesDialog::tr ("Use 2–3 letters or digits per excluded prefix, without punctuation (e.g. KH6).");
    return {};
  }

  QString format_wanted_summary (QString const& raw)
  {
    if (raw.trimmed ().isEmpty ())
      return DecodeRulesDialog::tr ("No entries yet. Paste callsigns, 4-character grids, prefixes, or directional CQs.");

    // Mirror RuleSet::LegacyList parsing for live feedback.
    QStringList calls;
    QStringList directions;
    QStringList prefixes;
    QStringList exclusions;
    static QRegularExpression const token_re {QStringLiteral (R"((?:\A|(?<=[,;]))([^,;]+)(?=([,;])))")};
    auto tokens = token_re.globalMatch (raw);
    while (tokens.hasNext ())
      {
        auto const token = tokens.next ();
        auto const text = token.captured (1).trimmed ().toUpper ();
        if (text.isEmpty ()) continue;
        if (token.captured (2) == QLatin1String (","))
          {
            static QRegularExpression const letters_only {QStringLiteral (R"(^[A-Z]{2,4}$)")};
            if (letters_only.match (text).hasMatch ())
              {
                if (!directions.contains (text)) directions << text;
              }
            else if (!calls.contains (text)) calls << text;
          }
        else if (!prefixes.contains (text)) prefixes << text;
      }
    static QRegularExpression const exclusion_re {QStringLiteral (R"(!([^!]{2,3})(?=!))")};
    auto excl_it = exclusion_re.globalMatch (raw);
    while (excl_it.hasNext ())
      {
        auto const text = excl_it.next ().captured (1).toUpper ();
        if (!exclusions.contains (text)) exclusions << text;
      }
    for (auto const& part : raw.split (QLatin1Char (',')))
      {
        auto const text = part.trimmed ().toUpper ();
        static QRegularExpression const letters_only {QStringLiteral (R"(^[A-Z]{2,4}$)")};
        if (letters_only.match (text).hasMatch () && !directions.contains (text))
          directions << text;
      }

    QStringList summary;
    if (!calls.isEmpty ())
      summary << (calls.size () == 1 ? DecodeRulesDialog::tr ("1 callsign/grid")
                                     : DecodeRulesDialog::tr ("%1 callsigns/grids").arg (calls.size ()));
    if (!directions.isEmpty ())
      summary << (directions.size () == 1 ? DecodeRulesDialog::tr ("1 directional CQ (%1)").arg (directions.first ())
                                          : DecodeRulesDialog::tr ("%1 directional CQs").arg (directions.size ()));
    if (!prefixes.isEmpty ())
      summary << (prefixes.size () == 1 ? DecodeRulesDialog::tr ("1 prefix (%1)").arg (prefixes.first ())
                                        : DecodeRulesDialog::tr ("%1 prefixes").arg (prefixes.size ()));
    if (!exclusions.isEmpty ())
      summary << (exclusions.size () == 1 ? DecodeRulesDialog::tr ("1 exclusion (%1)").arg (exclusions.first ())
                                          : DecodeRulesDialog::tr ("%1 exclusions (%2)").arg (exclusions.size ()).arg (exclusions.join (QStringLiteral (", "))));

    return summary.isEmpty () ? DecodeRulesDialog::tr ("Parsed: no active callsign, prefix, or directional CQ tokens yet.")
                              : DecodeRulesDialog::tr ("Parsed: %1.").arg (summary.join (QStringLiteral (" · ")));
  }

  class RuleListDelegate final : public QStyledItemDelegate
  {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint (QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
      if (index.data (RoleSectionHeader).toBool ())
        {
          auto font = option.font;
          font.setBold (true);
          font.setPointSizeF (std::max (8.0, font.pointSizeF () * 0.9));
          QFontMetrics const fm {font};
          return {option.rect.width (), fm.height () + (index.row () > 0 ? 12 : 8)};
        }
      QFontMetrics const fm {option.font};
      return {option.rect.width (), std::max (26, fm.height () + 10)};
    }

    void paint (QPainter * painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
      painter->save ();
      if (index.data (RoleSectionHeader).toBool ())
        {
          if (index.row () > 0)
            {
              auto line_color = option.palette.color (QPalette::Mid);
              line_color.setAlpha (110);
              painter->setPen (line_color);
              auto const y = option.rect.top () + 4;
              painter->drawLine (option.rect.left () + 6, y, option.rect.right () - 6, y);
            }
          auto font = option.font;
          font.setBold (true);
          font.setPointSizeF (std::max (8.0, font.pointSizeF () * 0.9));
          painter->setFont (font);
          auto text_color = option.palette.color (QPalette::Text);
          text_color.setAlpha (185);
          painter->setPen (text_color);
          auto rect = option.rect.adjusted (8, index.row () > 0 ? 6 : 2, -8, -2);
          painter->drawText (rect, Qt::AlignLeft | Qt::AlignVCenter, index.data (Qt::DisplayRole).toString ());
          painter->restore ();
          return;
        }

      QStyleOptionViewItem opt {option};
      initStyleOption (&opt, index);
      auto const * style = opt.widget ? opt.widget->style () : QApplication::style ();
      opt.text.clear ();
      style->drawControl (QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

      auto content = style->subElementRect (QStyle::SE_ItemViewItemText, &opt, opt.widget);
      content.adjust (4, 0, -6, 0);
      if (content.width () <= 0)
        {
          painter->restore ();
          return;
        }

      bool const selected = opt.state.testFlag (QStyle::State_Selected);
      bool const enabled_rule = index.data (RoleRuleEnabled).toBool ();

      int left = content.left ();
      if (index.data (RoleHasSwatch).toBool ())
        {
          bool const swatch_active = index.data (RoleSwatchActive).toBool ();
          auto const bg = index.data (RoleSwatchBg).value<QColor> ();
          auto const fg = index.data (RoleSwatchFg).value<QColor> ();
          int const swatch_w = 24;
          int const swatch_h = std::min (17, std::max (14, content.height () - 6));
          QRect const swatch_rect {left, content.center ().y () - swatch_h / 2, swatch_w, swatch_h};
          painter->save ();
          painter->setRenderHint (QPainter::Antialiasing, true);
          if (!swatch_active) painter->setOpacity (0.35);
          auto const fill = bg.isValid () ? bg : opt.palette.color (QPalette::Base);
          auto border = opt.palette.color (QPalette::Mid);
          border.setAlpha (bg.isValid () ? 120 : 180);
          painter->setBrush (fill);
          painter->setPen (QPen {border, 1.0});
          painter->drawRoundedRect (QRectF {swatch_rect}.adjusted (0.5, 0.5, -0.5, -0.5), 3.0, 3.0);
          auto swatch_font = opt.font;
          swatch_font.setPointSizeF (std::max (7.5, opt.font.pointSizeF () * 0.8));
          swatch_font.setBold (true);
          painter->setFont (swatch_font);
          auto const text_pen = fg.isValid () ? fg : Theme::contrastingText (fill);
          painter->setPen (text_pen);
          painter->drawText (swatch_rect, Qt::AlignCenter, QStringLiteral ("Aa"));
          painter->restore ();
          left = swatch_rect.right () + 7;
        }

      auto const badges = index.data (RoleBadges).toStringList ();
      int right = content.right ();
      if (!badges.isEmpty ())
        {
          auto badge_font = opt.font;
          badge_font.setPointSizeF (std::max (7.5, opt.font.pointSizeF () * 0.78));
          QFontMetrics const bfm {badge_font};
          int const badge_h = std::min (17, bfm.height () + 3);
          int const badge_y = content.center ().y () - badge_h / 2;
          painter->save ();
          painter->setRenderHint (QPainter::Antialiasing, true);
          painter->setFont (badge_font);
          for (int i = badges.size () - 1; i >= 0; --i)
            {
              auto const& badge = badges.at (i);
              int const badge_w = bfm.horizontalAdvance (badge) + 10;
              if (right - badge_w < left + 40) break;
              QRect const badge_rect {right - badge_w + 1, badge_y, badge_w, badge_h};
              QColor pill_bg = selected ? opt.palette.color (QPalette::HighlightedText)
                                        : opt.palette.color (QPalette::Text);
              pill_bg.setAlpha (selected ? 45 : (enabled_rule ? 26 : 16));
              QColor pill_fg = selected ? opt.palette.color (QPalette::HighlightedText)
                                        : opt.palette.color (QPalette::Text);
              if (!selected && !enabled_rule) pill_fg.setAlpha (145);
              painter->setBrush (pill_bg);
              painter->setPen (Qt::NoPen);
              painter->drawRoundedRect (badge_rect, 3.0, 3.0);
              painter->setPen (pill_fg);
              painter->drawText (badge_rect, Qt::AlignCenter, badge);
              right = badge_rect.left () - 4;
            }
          painter->restore ();
        }

      QRect const title_rect {left, content.top (), std::max (0, right - left), content.height ()};
      auto const title = index.data (RoleTitle).toString ();
      QColor title_color = selected ? opt.palette.color (QPalette::HighlightedText)
                                    : opt.palette.color (QPalette::Text);
      if (!selected && !enabled_rule) title_color.setAlpha (155);
      painter->setFont (opt.font);
      painter->setPen (title_color);
      QFontMetrics const tfm {opt.font};
      painter->drawText (title_rect, Qt::AlignLeft | Qt::AlignVCenter,
                         tfm.elidedText (title, Qt::ElideRight, title_rect.width ()));
      painter->restore ();
    }
  };

  class RuleListWidget final : public QListWidget
  {
  public:
    std::function<void (QString const&, int, bool)> on_reorder;

    explicit RuleListWidget (QWidget * parent = nullptr)
      : QListWidget {parent}
    {
      setDragEnabled (true);
      setAcceptDrops (true);
      setDropIndicatorShown (true);
      setDragDropMode (QAbstractItemView::InternalMove);
      setDefaultDropAction (Qt::MoveAction);
      setSelectionMode (QAbstractItemView::SingleSelection);
    }

  protected:
    QStringList mimeTypes () const override
    {
      return {QStringLiteral ("application/x-wsjtx-decode-rule")};
    }

    void startDrag (Qt::DropActions actions) override
    {
      if (!(actions & Qt::MoveAction) || !currentIndex ().flags ().testFlag (Qt::ItemIsDragEnabled)) return;
      source_ = currentIndex ();
      destination_ = -1;
      auto const id = source_.data (RoleRuleId).toString ();
      bool const custom = source_.data (RoleRuleIndex).toInt () >= 0;
      auto * drag = new QDrag {this};
      auto * data = new QMimeData;
      data->setData (mimeTypes ().first (), (custom ? "rule:" : "color:") + id.toUtf8 ());
      drag->setMimeData (data);
      auto const rect = visualRect (source_);
      drag->setPixmap (viewport ()->grab (rect));
      drag->setHotSpot (viewport ()->mapFromGlobal (QCursor::pos ()) - rect.topLeft ());

      // Qt's default startDrag removes the selection after a move. Only the editor owns rule order.
      QPointer<RuleListWidget> guard {this};
      auto const action = drag->exec (Qt::MoveAction);
      if (!guard) return;
      bool const valid = source_.isValid ();
      source_ = QModelIndex {};
      if (valid && action == Qt::MoveAction && destination_ >= 0 && on_reorder)
        on_reorder (id, destination_, custom);
    }

    void dragMoveEvent (QDragMoveEvent * event) override
    {
      QListWidget::dragMoveEvent (event);
      if (destination (event) < 0) event->ignore ();
    }

    void dropEvent (QDropEvent * event) override
    {
      destination_ = destination (event);
      if (destination_ < 0) event->ignore ();
      else
        {
          event->setDropAction (Qt::MoveAction);
          event->accept ();
        }
      stopAutoScroll ();
      setState (NoState);
      viewport ()->update ();
    }

  private:
    int destination (QDropEvent const * event) const
    {
      if (event->source () != this || !source_.isValid ()) return -1;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      auto const target = indexAt (event->position ().toPoint ());
#else
      auto const target = indexAt (event->pos ());
#endif
      if (!target.isValid ()) return -1;
      auto const role = source_.data (RoleRuleIndex).toInt () >= 0 ? RoleRuleIndex : RoleColorIndex;
      int const from = source_.data (role).toInt ();
      int const to = target.data (role).toInt ();
      if (from < 0 || to < 0) return -1;
      auto const boundary = to + (dropIndicatorPosition () == BelowItem ? 1 : 0);
      return boundary - (from < boundary ? 1 : 0);
    }

    QPersistentModelIndex source_;
    int destination_ {-1};
  };

  enum class PredicateGroup { Message, Sender, Location, Reception, History };

  enum class Predicate
  {
    CallingCQ, DirectedCQ, AddressedToMe, FinishingQso,
    MessageHasText, MessageHasToken, MessageMatchesRegex,
    SenderIs, SenderStartsWith, SenderContains, SenderMatchesRegex, Watchlist,
    DxccPrefixIs, ContinentIs, Subdivision, HasReportedGrid, GridWithin, Distance, Bearing,
    BandIs, ModeIs, SnrAtLeast, SnrAtMost, SnrBetween, AudioFrequency, AbsoluteDT,
    WorkedCallsign, WorkedDxcc, WorkedGrid, WorkedSubdivision, LotWListed, LotWUploadAge
  };

  struct PredicateType
  {
    Predicate type;
    PredicateGroup group;
    Field field;
    Operator operation;
    char const * label;
  };

  PredicateType const predicate_types[] = {
    {Predicate::CallingCQ, PredicateGroup::Message, Field::CallingCQ, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Calling CQ")},
    {Predicate::DirectedCQ, PredicateGroup::Message, Field::DirectedCQ, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Directed CQ")},
    {Predicate::AddressedToMe, PredicateGroup::Message, Field::AddressedToMe, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Addressed to me")},
    {Predicate::FinishingQso, PredicateGroup::Message, Field::FinishingQso, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Finishing a QSO")},
    {Predicate::MessageHasText, PredicateGroup::Message, Field::Message, Operator::Contains, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Message contains text")},
    {Predicate::MessageHasToken, PredicateGroup::Message, Field::Message, Operator::ContainsToken, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Message contains token")},
    {Predicate::MessageMatchesRegex, PredicateGroup::Message, Field::Message, Operator::Regex, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Message matches regular expression")},
    {Predicate::SenderIs, PredicateGroup::Sender, Field::FullCallsign, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender callsign (Exact)")},
    {Predicate::SenderStartsWith, PredicateGroup::Sender, Field::FullCallsign, Operator::StartsWith, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender callsign (Prefix)")},
    {Predicate::SenderContains, PredicateGroup::Sender, Field::FullCallsign, Operator::Contains, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender callsign (Substring)")},
    {Predicate::SenderMatchesRegex, PredicateGroup::Sender, Field::FullCallsign, Operator::Regex, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender callsign (Regular expression)")},
    {Predicate::Watchlist, PredicateGroup::Sender, Field::Watchlist, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender is on watchlist")},
    {Predicate::DxccPrefixIs, PredicateGroup::Location, Field::DXCCPrefix, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender matches DXCC prefix")},
    {Predicate::ContinentIs, PredicateGroup::Location, Field::Continent, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender continent is")},
    {Predicate::Subdivision, PredicateGroup::Location, Field::Subdivision, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender state or province is")},
    {Predicate::HasReportedGrid, PredicateGroup::Location, Field::ReportedGrid, Operator::IsPresent, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Has reported grid")},
    {Predicate::GridWithin, PredicateGroup::Location, Field::ReportedGrid, Operator::GridWithin, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender grid is within")},
    {Predicate::Distance, PredicateGroup::Location, Field::Distance, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Estimated distance")},
    {Predicate::Bearing, PredicateGroup::Location, Field::Bearing, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Estimated bearing")},
    {Predicate::BandIs, PredicateGroup::Reception, Field::Band, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Receive band is")},
    {Predicate::ModeIs, PredicateGroup::Reception, Field::Mode, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Receive mode is")},
    {Predicate::SnrAtLeast, PredicateGroup::Reception, Field::SNR, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "SNR is at least")},
    {Predicate::SnrAtMost, PredicateGroup::Reception, Field::SNR, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "SNR is at most")},
    {Predicate::SnrBetween, PredicateGroup::Reception, Field::SNR, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "SNR is between")},
    {Predicate::AudioFrequency, PredicateGroup::Reception, Field::AudioFrequency, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Audio frequency")},
    {Predicate::AbsoluteDT, PredicateGroup::Reception, Field::AbsoluteDT, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Absolute DT")},
    {Predicate::WorkedCallsign, PredicateGroup::History, Field::History, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender callsign history")},
    {Predicate::WorkedDxcc, PredicateGroup::History, Field::History, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender DXCC entity history")},
    {Predicate::WorkedGrid, PredicateGroup::History, Field::History, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender grid history")},
    {Predicate::WorkedSubdivision, PredicateGroup::History, Field::History, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Sender state or province history")},
    {Predicate::LotWListed, PredicateGroup::History, Field::LoTWListed, Operator::EqualsAny, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "LoTW listed")},
    {Predicate::LotWUploadAge, PredicateGroup::History, Field::LoTWUploadAge, Operator::Range, QT_TRANSLATE_NOOP ("DecodeRulesDialog", "Last LoTW upload within")}
  };

  enum class HistoryStatus
  {
    NotWorked,
    Worked,
    ConfirmedLoTW,
    NotConfirmedLoTW,
    WorkedUnconfirmedLoTW,
    NotWorkedUnconfirmedLoTW
  };

  HistoryStatus history_status_for (Condition const& condition)
  {
    bool const match = condition.values_.value (0) == QLatin1String {"true"};
    switch (condition.history_.criterion_)
      {
      case Criterion::Confirmed:
        return match ? HistoryStatus::ConfirmedLoTW : HistoryStatus::NotConfirmedLoTW;
      case Criterion::WorkedUnconfirmed:
        return match ? HistoryStatus::WorkedUnconfirmedLoTW : HistoryStatus::NotWorkedUnconfirmedLoTW;
      case Criterion::Worked:
      default:
        return match ? HistoryStatus::Worked : HistoryStatus::NotWorked;
      }
  }

  void apply_history_status (Condition& condition, HistoryStatus status)
  {
    auto& history = condition.history_;
    switch (status)
      {
      case HistoryStatus::NotWorked:
        history.criterion_ = Criterion::Worked;
        history.confirmation_policy_ = {};
        condition.values_ = QStringList {QStringLiteral ("false")};
        break;
      case HistoryStatus::Worked:
        history.criterion_ = Criterion::Worked;
        history.confirmation_policy_ = {};
        condition.values_ = QStringList {QStringLiteral ("true")};
        break;
      case HistoryStatus::ConfirmedLoTW:
        history.criterion_ = Criterion::Confirmed;
        history.confirmation_policy_ = {QStringLiteral ("lotw-only"), {QStringLiteral ("LoTW")}};
        condition.values_ = QStringList {QStringLiteral ("true")};
        break;
      case HistoryStatus::NotConfirmedLoTW:
        history.criterion_ = Criterion::Confirmed;
        history.confirmation_policy_ = {QStringLiteral ("lotw-only"), {QStringLiteral ("LoTW")}};
        condition.values_ = QStringList {QStringLiteral ("false")};
        break;
      case HistoryStatus::WorkedUnconfirmedLoTW:
        history.criterion_ = Criterion::WorkedUnconfirmed;
        history.confirmation_policy_ = {QStringLiteral ("lotw-only"), {QStringLiteral ("LoTW")}};
        condition.values_ = QStringList {QStringLiteral ("true")};
        break;
      case HistoryStatus::NotWorkedUnconfirmedLoTW:
        history.criterion_ = Criterion::WorkedUnconfirmed;
        history.confirmation_policy_ = {QStringLiteral ("lotw-only"), {QStringLiteral ("LoTW")}};
        condition.values_ = QStringList {QStringLiteral ("false")};
        break;
      }
  }

  QString new_id ()
  {
    return QUuid::createUuid ().toString (QUuid::WithoutBraces);
  }

  Dimension history_dimension (Predicate type)
  {
    if (type == Predicate::WorkedDxcc) return Dimension::DXCC;
    if (type == Predicate::WorkedGrid) return Dimension::Grid;
    if (type == Predicate::WorkedSubdivision) return Dimension::Subdivision;
    return Dimension::Callsign;
  }

  bool yes_no_field (Field field)
  {
    return field == Field::CallingCQ || field == Field::AddressedToMe
      || field == Field::FinishingQso || field == Field::LoTWListed;
  }

  double default_range_maximum (Field field)
  {
    switch (field)
      {
      case Field::AudioFrequency: return 3000.;
      case Field::AbsoluteDT: return 2.;
      case Field::Distance: return 1000.;
      case Field::Bearing: return 360.;
      case Field::LoTWUploadAge: return 30.;
      default: return 0.;
      }
  }

  Predicate predicate_for (Condition const& condition)
  {
    if (condition.field_ == Field::ReportedGrid && condition.operator_ == Operator::IsMissing)
      return Predicate::HasReportedGrid;
    if (condition.field_ == Field::SNR && condition.operator_ == Operator::Range)
      return condition.has_minimum_ && condition.has_maximum_ ? Predicate::SnrBetween
        : condition.has_minimum_ ? Predicate::SnrAtLeast : Predicate::SnrAtMost;
    for (auto const& entry : predicate_types)
      if (entry.field == condition.field_ && entry.operation == condition.operator_
          && (entry.field != Field::History || history_dimension (entry.type) == condition.history_.dimension_))
        return entry.type;
    return Predicate::MessageHasText;
  }

  Condition new_condition (Predicate type)
  {
    auto const found = std::find_if (std::cbegin (predicate_types), std::cend (predicate_types),
                                     [type] (PredicateType const& candidate) {return candidate.type == type;});
    auto const& entry = found != std::cend (predicate_types) ? *found : predicate_types[0];
    Condition condition;
    condition.field_ = entry.field;
    condition.operator_ = entry.operation;
    if (entry.field == Field::SNR)
      {
        condition.has_minimum_ = type != Predicate::SnrAtMost;
        condition.has_maximum_ = type != Predicate::SnrAtLeast;
      }
    else if (entry.operation == Operator::Range)
      {
        condition.has_minimum_ = entry.field != Field::LoTWUploadAge;
        condition.has_maximum_ = true;
        condition.maximum_ = default_range_maximum (entry.field);
      }
    if (entry.field == Field::History)
      {
        condition.history_.dimension_ = history_dimension (type);
        condition.history_.band_selector_.kind_ = Scope::CurrentReception;
        condition.values_ = QStringList {QStringLiteral ("false")};
      }
    else if (yes_no_field (entry.field))
      condition.values_ = QStringList {QStringLiteral ("true")};
    return condition;
  }

  Expression new_expression (Kind kind)
  {
    Expression result;
    result.kind_ = kind;
    if (kind == Kind::Predicate) result.condition_ = new_condition (Predicate::MessageHasText);
    else result.children_ << new_expression (Kind::Predicate);
    return result;
  }

  QColor default_background () { return QColor {QStringLiteral ("#ffd76b")}; }

  bool is_highlight (Action kind)
  {
    return kind == Action::Background || kind == Action::Foreground;
  }

  QString theme_color_note (bool is_builtin)
  {
    if (Theme::systemContrast ())
      return DecodeRulesDialog::tr ("System Contrast is active; rule highlight colors are suppressed.");
    if (Theme::nightRendering ())
      return DecodeRulesDialog::tr ("Night Red uses theme colors. Choose another interface theme to edit saved RGB colors.");
    if (Theme::activeId () == Theme::Id::ColorblindSafe)
      return is_builtin
        ? DecodeRulesDialog::tr ("Colorblind Safe adapts default highlighting colors. Custom colors retain their saved values.")
        : DecodeRulesDialog::tr ("Colorblind Safe keeps custom rule colors at their saved values.");
    return {};
  }

  struct ActionGroup
  {
    bool is_highlight_group {false};
    QString scope;
    int bg_index {-1};
    int fg_index {-1};
    int other_index {-1};
  };

  QList<ActionGroup> build_action_groups (QList<PolicyAction> const& actions, bool merge_reverse_pair = false)
  {
    QList<ActionGroup> groups;
    for (int index = 0; index < actions.size (); ++index)
      {
        auto const& action = actions.at (index);
        if (action.kind_ == Action::Background)
          {
            auto const scope = action.target_ == QLatin1String {"row"} ? QStringLiteral ("row") : QStringLiteral ("sender");
            ActionGroup group;
            group.is_highlight_group = true;
            group.scope = scope;
            group.bg_index = index;
            if (index + 1 < actions.size ())
              {
                auto const& next = actions.at (index + 1);
                auto const next_scope = next.target_ == QLatin1String {"row"} ? QStringLiteral ("row") : QStringLiteral ("sender");
                if (next.kind_ == Action::Foreground && next_scope == scope)
                  {
                    group.fg_index = index + 1;
                    ++index;
                  }
              }
            groups << group;
          }
        else if (action.kind_ == Action::Foreground)
          {
            auto const scope = action.target_ == QLatin1String {"row"} ? QStringLiteral ("row") : QStringLiteral ("sender");
            ActionGroup group;
            group.is_highlight_group = true;
            group.scope = scope;
            group.fg_index = index;
            if (merge_reverse_pair && index + 1 < actions.size ())
              {
                auto const& next = actions.at (index + 1);
                auto const next_scope = next.target_ == QLatin1String {"row"} ? QStringLiteral ("row") : QStringLiteral ("sender");
                if (next.kind_ == Action::Background && next_scope == scope)
                  {
                    group.bg_index = index + 1;
                    ++index;
                  }
              }
            groups << group;
          }
        else
          {
            ActionGroup group;
            group.other_index = index;
            groups << group;
          }
      }
    return groups;
  }

  void normalize_highlight_action_pairs (QList<PolicyAction>& actions)
  {
    auto const groups = build_action_groups (actions, true);
    QList<PolicyAction> normalized;
    normalized.reserve (groups.size () * 2);
    for (auto const& group : groups)
      {
        if (group.is_highlight_group)
          {
            if (group.bg_index >= 0) normalized << actions.at (group.bg_index);
            else normalized << PolicyAction {new_id (), Action::Background, ActionScope::Decode, group.scope, QColor {}};
            if (group.fg_index >= 0) normalized << actions.at (group.fg_index);
            else normalized << PolicyAction {new_id (), Action::Foreground, ActionScope::Decode, group.scope, QColor {}};
          }
        else
          {
            normalized << actions.at (group.other_index);
          }
      }
    actions = std::move (normalized);
  }

  // Keep short groups of controls together when they fit, and wrap at control boundaries.
  class WrappingRow final : public QHBoxLayout
  {
  public:
    bool hasHeightForWidth () const override {return true;}
    int heightForWidth (int width) const override {return arrange ({0, 0, width, 0}, false);}
    QSize minimumSize () const override
    {
      QSize size;
      for (int i = 0; i < count (); ++i) size = size.expandedTo (itemAt (i)->minimumSize ());
      return size;
    }
    void setGeometry (QRect const& rect) override
    {
      QLayout::setGeometry (rect);
      arrange (rect, true);
    }

  private:
    int arrange (QRect const& rect, bool apply) const
    {
      int x = 0, y = 0, height = 0;
      for (int i = 0; i < count (); ++i)
        {
          auto * item = itemAt (i);
          if (item->isEmpty ()) continue;
          auto const size = item->sizeHint ();
          if (x && x + size.width () > rect.width ())
            {
              y += height + spacing ();
              x = height = 0;
            }
          if (apply)
            {
              QRect const cell {rect.x () + x, rect.y () + y, std::min (rect.width (), size.width ()), size.height ()};
              item->setGeometry (QStyle::visualRect (parentWidget ()->layoutDirection (), rect, cell));
            }
          x += size.width () + spacing ();
          height = std::max (height, size.height ());
        }
      return y + height;
    }
  };

  class HighlightColorEditor final : public QWidget
  {
  public:
    std::function<void (QColor const&)> on_background_changed;
    std::function<void (QColor const&)> on_foreground_changed;

    HighlightColorEditor (QFont const& decode_font, QColor background, QColor foreground,
                          bool sender_only,
                          std::function<Theme::TextStyle (QColor const&, QColor const&)> style_for,
                          QString const& bg_id, QString const& fg_id,
                          QString const& bg_clear_id, QString const& fg_clear_id,
                          QWidget * parent = nullptr)
      : QWidget {parent}
      , decode_font_ {decode_font}
      , background_ {background}
      , foreground_ {foreground}
      , sender_only_ {sender_only}
      , style_for_ {std::move (style_for)}
    {
      auto * layout = new QVBoxLayout {this};
      layout->setContentsMargins (0, 0, 0, 0);
      layout->setSpacing (4);

      auto add_channel = [&] (bool is_bg, QString const& label, QString const& id, QString const& clear_id,
                              QPushButton *& change_out, QPushButton *& clear_out) {
        auto * row = new WrappingRow;
        auto * change = new QPushButton {this};
        auto * clear = new QPushButton {DecodeRulesDialog::tr ("Clear"), this};
        change->setObjectName (id);
        change->setEnabled (!Theme::nightRendering ());
        if (!clear_id.isEmpty ()) clear->setObjectName (clear_id);
        clear->setAccessibleName (DecodeRulesDialog::tr ("Clear %1").arg (label));
        row->addWidget (change);
        row->addWidget (clear);
        layout->addLayout (row);
        change_out = change;
        clear_out = clear;

        connect (change, &QPushButton::clicked, this, [this, is_bg, label] {
          auto const current = is_bg ? background_ : foreground_;
          auto const chosen = QColorDialog::getColor (current.isValid () ? current : default_background (),
                                                      window (), label);
          if (!chosen.isValid ()) return;
          if (is_bg)
            {
              background_ = chosen;
              refresh ();
              if (on_background_changed) on_background_changed (chosen);
            }
          else
            {
              foreground_ = chosen;
              refresh ();
              if (on_foreground_changed) on_foreground_changed (chosen);
            }
        });
        connect (clear, &QPushButton::clicked, this, [this, is_bg] {
          if (is_bg)
            {
              background_ = QColor {};
              refresh ();
              if (on_background_changed) on_background_changed (QColor {});
            }
          else
            {
              foreground_ = QColor {};
              refresh ();
              if (on_foreground_changed) on_foreground_changed (QColor {});
            }
        });
      };

      add_channel (true, DecodeRulesDialog::tr ("Background color"), bg_id, bg_clear_id, bg_button_, bg_clear_);
      add_channel (false, DecodeRulesDialog::tr ("Foreground color"), fg_id, fg_clear_id, fg_button_, fg_clear_);

      sample_ = new QLabel {this};
      sample_->setFont (decode_font_);
      sample_->setAutoFillBackground (true);
      sample_->setMargin (4);
      sample_->setWordWrap (true);
      sample_->setTextFormat (sender_only_ ? Qt::RichText : Qt::PlainText);
      sample_->setAccessibleName (DecodeRulesDialog::tr ("Highlight color sample"));
      layout->addWidget (sample_);
      refresh ();
    }

  private:
    void refresh ()
    {
      auto update_button = [] (QPushButton * change, QPushButton * clear, QString const& label, QColor const& value) {
        bool const is_set = value.isValid ();
        QPixmap swatch {14, 14};
        if (is_set) swatch.fill (value);
        change->setIcon (is_set ? QIcon {swatch} : QIcon {});
        auto const name = is_set ? value.name () : DecodeRulesDialog::tr ("Unset");
        change->setText (DecodeRulesDialog::tr ("%1 — %2").arg (label, name));
        change->setAccessibleName (DecodeRulesDialog::tr ("%1, currently %2").arg (label, name));
        clear->setEnabled (is_set && !Theme::nightRendering ());
      };
      update_button (bg_button_, bg_clear_, DecodeRulesDialog::tr ("Background"), background_);
      update_button (fg_button_, fg_clear_, DecodeRulesDialog::tr ("Foreground"), foreground_);

      auto const style = style_for_ ? style_for_ (background_, foreground_) : Theme::TextStyle {{background_, foreground_}};
      auto const colors = Theme::renderText (style);
      auto const base_palette = parentWidget () ? parentWidget ()->palette () : palette ();
      auto pal = base_palette;
      if (sender_only_)
        {
          pal.setColor (QPalette::Window, base_palette.color (QPalette::Base));
          pal.setColor (QPalette::WindowText, base_palette.color (QPalette::Text));
          sample_->setPalette (pal);
          QStringList css;
          if (colors.background.isValid ()) css << QStringLiteral ("background-color:%1").arg (colors.background.name ());
          auto const fg = colors.background.isValid ()
            ? Theme::effectiveForeground (colors.background, colors.foreground) : colors.foreground;
          if (fg.isValid ()) css << QStringLiteral ("color:%1").arg (fg.name ());
          auto const span = css.isEmpty ()
            ? QStringLiteral ("K1ABC")
            : QStringLiteral ("<span style=\"%1\">K1ABC</span>").arg (css.join (QLatin1Char (';')));
          sample_->setText (QStringLiteral ("123456 -13  0.2 1000 ~  CQ %1 FN42").arg (span));
        }
      else
        {
          pal.setColor (QPalette::Window, colors.background.isValid () ? colors.background : base_palette.color (QPalette::Base));
          auto const fg = Theme::effectiveForeground (colors.background, colors.foreground);
          pal.setColor (QPalette::WindowText, fg.isValid () ? fg : base_palette.color (QPalette::Text));
          sample_->setPalette (pal);
          sample_->setText (QStringLiteral ("123456 -13  0.2 1000 ~  CQ K1ABC FN42"));
        }
    }

    QFont decode_font_;
    QColor background_;
    QColor foreground_;
    bool sender_only_ {false};
    std::function<Theme::TextStyle (QColor const&, QColor const&)> style_for_;
    QPushButton * bg_button_ {nullptr};
    QPushButton * bg_clear_ {nullptr};
    QPushButton * fg_button_ {nullptr};
    QPushButton * fg_clear_ {nullptr};
    QLabel * sample_ {nullptr};
  };

  PolicyAction new_action (Action kind, QString id = {})
  {
    PolicyAction result;
    result.id_ = id.isEmpty () ? new_id () : id;
    result.kind_ = kind;
    if (kind == Action::Background)
      {
        result.target_ = QStringLiteral ("sender");
        result.color_ = default_background ();
      }
    else if (kind == Action::Foreground)
      {
        result.target_ = QStringLiteral ("sender");
        result.color_ = QColor {QStringLiteral ("#ffffff")};
      }
    else if (kind == Action::Notify) result.target_ = QStringLiteral ("Wanted");
    else if (kind == Action::MarkWanted) result.target_ = QStringLiteral ("call-roster");
    else result.target_ = QStringLiteral ("band-activity");
    return result;
  }

  bool is_visibility (Action kind)
  {
    return kind == Action::AllowVisibility || kind == Action::SuppressVisibility;
  }

  bool matches_view (PolicyRule const& rule, int view)
  {
    return view == AllRules || std::any_of (rule.actions_.cbegin (), rule.actions_.cend (), [view] (PolicyAction const& action) {
      return view == Highlights ? is_highlight (action.kind_) : view == Alerts ? action.kind_ == Action::Notify : is_visibility (action.kind_);
    });
  }

  QString action_label (Action kind)
  {
    switch (kind)
      {
      case Action::Background:
      case Action::Foreground: return DecodeRulesDialog::tr ("Highlight");
      case Action::Notify: return DecodeRulesDialog::tr ("Play alert");
      case Action::SuppressVisibility: return DecodeRulesDialog::tr ("Hide from Band Activity");
      case Action::AllowVisibility: return DecodeRulesDialog::tr ("Keep in Band Activity");
      case Action::MarkWanted: return DecodeRulesDialog::tr ("Mark as Wanted");
      default: return {};
      }
  }

  QString action_channel_label (PolicyAction const& action)
  {
    if (action.kind_ == Action::Background)
      return action.target_ == QLatin1String {"row"}
        ? DecodeRulesDialog::tr ("row background")
        : DecodeRulesDialog::tr ("sender background");
    if (action.kind_ == Action::Foreground)
      return action.target_ == QLatin1String {"row"}
        ? DecodeRulesDialog::tr ("row text color")
        : DecodeRulesDialog::tr ("sender text color");
    return action_label (action.kind_);
  }

  QString rule_item_title (PolicyRule const& rule)
  {
    auto const name = rule.definition_.name_.trimmed ();
    return name.isEmpty () ? DecodeRulesDialog::tr ("Untitled rule") : name;
  }

  QString action_badge (Action kind)
  {
    if (is_highlight (kind)) return DecodeRulesDialog::tr ("Highlight");
    if (kind == Action::Notify) return DecodeRulesDialog::tr ("Alert");
    if (kind == Action::MarkWanted) return DecodeRulesDialog::tr ("Wanted");
    return DecodeRulesDialog::tr ("Filter");
  }

  QStringList rule_action_labels (PolicyRule const& rule, bool include_highlight = true)
  {
    QStringList labels;
    for (auto const& action : rule.actions_)
      {
        if (is_highlight (action.kind_) && !include_highlight) continue;
        auto const label = action_badge (action.kind_);
        if (!labels.contains (label)) labels << label;
      }
    if (!rule.definition_.enabled_) labels = QStringList {DecodeRulesDialog::tr ("Off")};
    return labels;
  }

  QString rule_item_text (PolicyRule const& rule)
  {
    QStringList labels;
    for (auto const& action : rule.actions_)
      {
        auto const label = action_badge (action.kind_);
        if (!labels.contains (label)) labels << label;
      }
    if (!rule.definition_.enabled_) labels << DecodeRulesDialog::tr ("Off");
    return rule_item_title (rule) + QStringLiteral (" · ") + labels.join (QStringLiteral (" · "));
  }

  bool expression_contains_text (Expression const& node, QString const& query)
  {
    if (node.kind_ == Kind::Predicate)
      {
        auto const& values = node.condition_.values_;
        return std::any_of (values.cbegin (), values.cend (), [&query] (QString const& value) {
          return value.contains (query, Qt::CaseInsensitive);
        });
      }
    return std::any_of (node.children_.cbegin (), node.children_.cend (), [&query] (Expression const& child) {
      return expression_contains_text (child, query);
    });
  }

  void clear_rows (QWidget * widget)
  {
    // Hiding a focused spin box can commit a value after its model index has changed.
    for (auto * spin : widget->findChildren<QAbstractSpinBox *> ()) spin->blockSignals (true);
    auto * layout = widget->layout ();
    while (auto * item = layout->takeAt (0))
      {
        auto * row = item->widget ();
        row->hide ();
        row->setParent (nullptr);
        row->deleteLater ();
        delete item;
      }
  }

  void compact_combo (QComboBox * combo, int characters = 12)
  {
    combo->setSizeAdjustPolicy (QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength (characters);
  }

  void add_logic_choices (QComboBox * combo)
  {
    combo->addItem (DecodeRulesDialog::tr ("All conditions match"), static_cast<int> (Kind::All));
    combo->addItem (DecodeRulesDialog::tr ("Any condition matches"), static_cast<int> (Kind::Any));
  }

  QStringList band_names ()
  {
    static auto const names = [] {
      QStringList result;
      for (auto const& band : Bands {}) result << band;
      return result;
    } ();
    return names;
  }

  QStringList mode_names ()
  {
    QStringList result;
    for (auto mode : {Modes::JT65, Modes::JT9, Modes::JT4, Modes::MSK144,
                      Modes::FT8, Modes::FT4, Modes::FST4, Modes::FST4W, Modes::Q65})
      result << QString::fromLatin1 (Modes::name (mode));
    return result;
  }

  QStringList condition_values (Field field, Operator operation, QString const& input)
  {
    if (operation == Operator::Regex || operation == Operator::Contains || operation == Operator::ContainsToken)
      return input.trimmed ().isEmpty () ? QStringList {} : QStringList {input};
    QStringList values;
    for (auto part : input.split (QLatin1Char (',')))
      {
        part = part.trimmed ();
        if (field == Field::Band) part.remove (QLatin1Char (' '));
        if (!part.isEmpty ()) values << part;
      }
    return values;
  }

  QString utc_text (QDateTime const& value)
  {
    return value.isValid () ? value.toUTC ().toString (value.time ().msec () ? Qt::ISODateWithMs : Qt::ISODate) : QString {};
  }

  QDateTime parse_utc (QString const& value)
  {
    auto const result = QDateTime::fromString (value, Qt::ISODate);
    return utc_text (result) == value ? result : QDateTime {};
  }

  QString sender_operation_name (Operator operation)
  {
    switch (operation)
      {
      case Operator::EqualsAny: return QStringLiteral ("EXACT");
      case Operator::StartsWith: return QStringLiteral ("PREFIX");
      case Operator::Contains: return QStringLiteral ("SUBSTRING");
      case Operator::Regex: return QStringLiteral ("REGEX");
      default: return {};
      }
  }

  bool edit_watchlist (QWidget * parent, QList<Watchlist> const& watchlists, Watchlist& item)
  {
    QDialog dialog {parent};
    dialog.setObjectName (QStringLiteral ("decode_rule_watchlist_editor"));
    dialog.setWindowTitle (DecodeRulesDialog::tr ("Edit Watchlist"));
    auto * layout = new QFormLayout {&dialog};
    layout->setRowWrapPolicy (QFormLayout::WrapLongRows);
    auto * name = new QLineEdit {item.name_, &dialog};
    name->setObjectName (QStringLiteral ("decode_rule_watchlist_name"));
    name->setMaxLength (128);
    layout->addRow (DecodeRulesDialog::tr ("&Name"), name);
    auto * starts = new QLineEdit {utc_text (item.starts_), &dialog};
    auto * ends = new QLineEdit {utc_text (item.ends_), &dialog};
    for (auto * field : {starts, ends}) field->setPlaceholderText (QStringLiteral ("2027-01-01T00:00:00Z"));
    layout->addRow (DecodeRulesDialog::tr ("&Starts (UTC, optional)"), starts);
    layout->addRow (DecodeRulesDialog::tr ("&Ends (UTC, optional)"), ends);
    QStringList pattern_lines;
    for (auto const& pattern : item.senders_)
      pattern_lines << sender_operation_name (pattern.operation ()) + QLatin1Char (' ') + pattern.value ();
    auto * patterns = new QPlainTextEdit {pattern_lines.join (QLatin1Char ('\n')), &dialog};
    patterns->setObjectName (QStringLiteral ("decode_rule_watchlist_patterns"));
    patterns->setTabChangesFocus (true);
    patterns->setPlaceholderText (QStringLiteral ("EXACT K1ABC\nPREFIX DL\nSUBSTRING /P\nREGEX ^VE[1-9]"));
    layout->addRow (DecodeRulesDialog::tr ("Sender &patterns (one per line)"), patterns);
    QStringList slot_lines;
    for (auto const& slot : item.slots_)
      slot_lines << slot.dxcc_prefix_ + QLatin1Char (' ') + slot.band_;
    auto * slot_entries = new QPlainTextEdit {slot_lines.join (QLatin1Char ('\n')), &dialog};
    slot_entries->setObjectName (QStringLiteral ("decode_rule_watchlist_slots"));
    slot_entries->setTabChangesFocus (true);
    slot_entries->setPlaceholderText (QStringLiteral ("K 6m\nDL 20m"));
    layout->addRow (DecodeRulesDialog::tr ("DXCC &primary prefix and band (one pair per line)"), slot_entries);
    auto * error = new QLabel {&dialog};
    error->setWordWrap (true);
    layout->addRow (error);
    auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
    layout->addRow (buttons);
    QObject::connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect (buttons, &QDialogButtonBox::accepted, &dialog, [&] {
      Watchlist candidate;
      candidate.id_ = item.id_;
      candidate.name_ = name->text ().trimmed ();
      if (candidate.name_.isEmpty () || std::any_of (watchlists.cbegin (), watchlists.cend (), [&] (Watchlist const& other) {
            return other.id_ != candidate.id_ && other.name_.compare (candidate.name_, Qt::CaseInsensitive) == 0;
          }))
        {
          error->setText (DecodeRulesDialog::tr ("Enter a unique watchlist name."));
          return;
        }
      auto const from = starts->text ().trimmed ();
      auto const until = ends->text ().trimmed ();
      candidate.starts_ = parse_utc (from);
      candidate.ends_ = parse_utc (until);
      if ((!from.isEmpty () && !candidate.starts_.isValid ()) || (!until.isEmpty () && !candidate.ends_.isValid ())
          || (candidate.starts_.isValid () && candidate.ends_.isValid () && candidate.starts_ >= candidate.ends_))
        {
          error->setText (DecodeRulesDialog::tr ("Enter UTC dates in YYYY-MM-DDThh:mm:ssZ format. The end must follow the start."));
          return;
        }
      static QRegularExpression const whitespace {QStringLiteral (R"(\s+)")};
      for (auto const& raw : patterns->toPlainText ().split (QLatin1Char ('\n')))
        {
          auto const line = raw.trimmed ();
          if (line.isEmpty ()) continue;
          auto const split = whitespace.match (line);
          auto const prefix = split.hasMatch () ? line.left (split.capturedStart ()).toUpper () : QString {};
          auto const pattern = split.hasMatch () ? line.mid (split.capturedEnd ()) : QString {};
          std::optional<Operator> operation;
          for (auto choice : {Operator::EqualsAny, Operator::StartsWith, Operator::Contains, Operator::Regex})
            if (prefix == sender_operation_name (choice)) operation = choice;
          if (!operation)
            {
              error->setText (DecodeRulesDialog::tr ("Start each sender pattern with EXACT, PREFIX, SUBSTRING, or REGEX."));
              return;
            }
          SenderPattern const sender {*operation, pattern};
          if (!sender.valid ())
            {
              error->setText (DecodeRulesDialog::tr ("Enter a valid sender pattern after %1.").arg (prefix));
              return;
            }
          candidate.senders_ << sender;
        }
      static QRegularExpression const prefix_format {QStringLiteral (R"(\A[A-Z0-9]+(?:/[A-Z0-9]+)*\z)")};
      auto const bands = band_names ();
      for (auto const& raw : slot_entries->toPlainText ().split (QLatin1Char ('\n')))
        {
          auto const parts = raw.trimmed ().split (whitespace, Qt::SkipEmptyParts);
          if (parts.isEmpty ()) continue;
          auto const prefix = parts.value (0).toUpper ();
          auto const band = parts.value (1).toLower ();
          if (parts.size () != 2 || prefix.size () > 32 || !prefix_format.match (prefix).hasMatch ()
              || !bands.contains (band, Qt::CaseInsensitive))
            {
              error->setText (DecodeRulesDialog::tr ("Enter one DXCC primary prefix and one receive band per line, for example DL 20m."));
              return;
            }
          candidate.slots_ << BandSlot {prefix, band};
        }
      if (candidate.senders_.isEmpty () && candidate.slots_.isEmpty ())
        {
          error->setText (DecodeRulesDialog::tr ("Enter at least one sender pattern or band slot."));
          return;
        }
      if (candidate.senders_.size () + candidate.slots_.size () > 4096)
        {
          error->setText (DecodeRulesDialog::tr ("A watchlist can contain up to 4096 entries."));
          return;
        }
      item = std::move (candidate);
      dialog.accept ();
    });
    return dialog.exec () == QDialog::Accepted;
  }

  EditorSample example (QString const& line, QString const& band, Radio::Frequency frequency,
                        char const * entity, char const * prefix, AD1CCty::Continent continent,
                        std::optional<bool> worked)
  {
    DecodedText const decoded {line};
    DecodeOperatingContext reception;
    reception.band = band;
    reception.mode = QStringLiteral ("FT8");
    reception.periodFrequency = frequency;
    reception.sequenceStart = QDateTime::currentDateTimeUtc ();
    reception.myCall = QStringLiteral ("W9XYZ");
    reception.myGrid = QStringLiteral ("EN52");
    ContextInputs inputs;
    inputs.evaluation_utc_ = reception.sequenceStart;
    AD1CCty::Record record;
    record.dxcc = {QString::fromLatin1 (entity), QString::fromLatin1 (entity), QString::fromLatin1 (prefix)};
    record.wae = record.dxcc;
    record.continent = continent;
    auto context = build_context (decoded, reception, [&record] (QString const&) {return record;}, AD1CCty::EntityView::DXCC, inputs);
    context.history_ = [worked] (CallCandidate const&, HistoryQuery const&) {
      auto const coverage = worked ? SourceCoverage::Complete : SourceCoverage::Unavailable;
      return HistoryFact {worked.has_value (), worked.value_or (false),
                          {FactSource::User, QStringLiteral ("example")}, coverage};
    };
    return {DecodeRulesDialog::tr ("Example · %1 · %2 · %3 dB").arg (band, context.message_).arg (context.snr_),
            std::move (context), line, SpecialOperatingActivity::NONE, false, reception.myCall, EditorSample::ExampleFacts {record, worked}};
  }

  QString path_name (QList<int> const& path)
  {
    QStringList parts;
    for (auto index : path) parts << QString::number (index + 1);
    return parts.join (QLatin1Char ('.'));
  }

  void disable_auto_default (QWidget * widget)
  {
    for (auto * button : widget->findChildren<QPushButton *> ()) button->setAutoDefault (false);
  }
  void append_default_examples (QList<EditorSample>& samples)
  {
    using C = AD1CCty::Continent;
    samples << example (QStringLiteral ("123456 -13  0.2 1000 ~  CQ W1AW FN31"), QStringLiteral ("6m"), 50313000, "United States", "K", C::NA, false)
            << example (QStringLiteral ("123456 -21  0.2 1000 ~  CQ VE2XYZ FN35"), QStringLiteral ("6m"), 50313000, "Canada", "VE", C::NA, false)
            << example (QStringLiteral ("123456 -14  0.2 1000 ~  CQ K1ABC FN42"), QStringLiteral ("6m"), 50313000, "United States", "K", C::NA, std::nullopt)
            << example (QStringLiteral ("123456 -10  0.2 1000 ~  CQ DL1ABC JO31"), QStringLiteral ("20m"), 14074000, "Germany", "DL", C::EU, true)
            << example (QStringLiteral ("123456 -10  0.2 1000 ~  CQ POTA W1AW FN31"), QStringLiteral ("20m"), 14074000, "United States", "K", C::NA, false)
            << example (QStringLiteral ("123456 -10  0.2 1000 ~  W9XYZ DL1ABC RR73"), QStringLiteral ("20m"), 14074000, "Germany", "DL", C::EU, true);
  }
}

struct DecodeRulesEditorWidget::BuiltinToggle
{
  QString key;
  QString label;
  RuleView view;
  char const * prerequisite {nullptr};
  bool modifier {false};
};

struct DecodeRulesEditorWidget::BuiltinItem
{
  enum Input { None, Keywords, WantedList, Territory };
  Section section;
  QString id;
  QString title;
  QString description;
  QList<BuiltinToggle> toggles;
  QString value_key {};
  Input input {None};
  int color {-1};
  std::optional<Theme::Text> swatch_role {};
  bool checkable {true};
};

DecodeRulesEditorWidget::DecodeRulesEditorWidget (QList<PolicyRule> rules, QList<EditorSample> samples, QWidget * parent,
                                                  BuiltinRuleSettings builtins,
                                                  std::function<BuiltinRulePreview (BuiltinRuleSettings const&, EditorSample const&)> builtin_preview,
                                                  bool audio_enabled, QFont decode_font)
  : QWidget {parent}
  , rules_ {std::move (rules)}
  , samples_ {}
  , builtins_ {std::move (builtins)}
  , builtin_preview_ {std::move (builtin_preview)}
  , audio_enabled_ {audio_enabled}
  , decode_font_ {decode_font == QFont {} ? QFontDatabase::systemFont (QFontDatabase::FixedFont) : decode_font}
  , list_ {new RuleListWidget {this}}
  , view_ {new QButtonGroup {this}}
  , search_ {new QLineEdit {this}}
  , new_rule_ {new QPushButton {tr ("New Rule"), this}}
  , up_ {new QPushButton {tr ("Up"), this}}
  , down_ {new QPushButton {tr ("Down"), this}}
  , remove_ {new QPushButton {tr ("Delete"), this}}
  , manage_ {new QToolButton {this}}
  , presets_separator_ {nullptr}
  , presets_menu_ {nullptr}
  , detail_ {new QWidget {this}}
  , builtin_detail_ {new QWidget {this}}
  , name_ {new QLineEdit {detail_}}
  , enabled_ {new QCheckBox {tr ("Enabled"), detail_}}
  , logic_ {new QComboBox {detail_}}
  , conditions_ {new QWidget {detail_}}
  , actions_ {new QWidget {detail_}}
  , add_action_ {new QPushButton {tr ("Add Action"), detail_}}
  , custom_color_note_ {new QLabel {detail_}}
  , visibility_scope_ {new QLabel {tr ("Visibility actions apply to Band Activity during normal operation. BP bypasses them."), detail_}}
  , sample_ {new QComboBox {this}}
  , show_hidden_colors_ {new QCheckBox {tr ("Show colors if visible"), this}}
  , preview_toggle_ {new QToolButton {this}}
  , preview_ {new QTextBrowser {this}}
  , validation_ {new QLabel {this}}
{
  setObjectName (QStringLiteral ("decode_rules_editor"));
  for (auto& item : rules_) normalize_highlight_action_pairs (item.actions_);

  auto * layout = new QVBoxLayout {this};
  layout->setContentsMargins (0, 0, 0, 0);
  layout->setSpacing (4);
  auto * vertical_splitter = new QSplitter {Qt::Vertical, this};
  vertical_splitter->setChildrenCollapsible (false);
  layout->addWidget (vertical_splitter, 1);

  auto * splitter = new QSplitter {Qt::Horizontal, vertical_splitter};
  splitter->setChildrenCollapsible (false);
  vertical_splitter->addWidget (splitter);

  auto * sidebar = new QWidget {splitter};
  sidebar->setMinimumWidth (220);
  auto * sidebar_layout = new QVBoxLayout {sidebar};
  sidebar_layout->setContentsMargins (0, 0, 0, 0);
  auto * view_bar = new QWidget {this};
  view_bar->setObjectName (QStringLiteral ("decode_rule_view"));
  view_bar->setAccessibleName (tr ("Show rules by action"));
  auto * view_layout = new WrappingRow;
  view_bar->setLayout (view_layout);
  view_layout->setContentsMargins (0, 0, 0, 0);
  view_layout->setSpacing (2);
  view_->setExclusive (true);
  struct ViewOption
  {
    RuleView view;
    char const * id;
    QString label;
    QString accessible;
  };
  QList<ViewOption> const view_options {
    {AllRules, "decode_rule_view_all", tr ("All"), tr ("All rules")},
    {Highlights, "decode_rule_view_highlights", tr ("Highlights"), tr ("Highlight rules")},
    {Alerts, "decode_rule_view_alerts", tr ("Alerts"), tr ("Alert rules")},
    {Filters, "decode_rule_view_filters", tr ("Filters"), tr ("Filter rules")},
  };
  for (auto const& option : view_options)
    {
      auto * button = new QToolButton {view_bar};
      button->setObjectName (QString::fromLatin1 (option.id));
      button->setText (option.label);
      button->setAccessibleName (option.accessible);
      button->setToolButtonStyle (Qt::ToolButtonTextOnly);
      button->setCheckable (true);
      button->setAutoRaise (false);
      button->setSizePolicy (QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
      view_->addButton (button, option.view);
      view_layout->addWidget (button);
    }
  if (auto * all_button = view_->button (AllRules)) all_button->setChecked (true);
  search_->setObjectName (QStringLiteral ("decode_rule_search"));
  search_->setAccessibleName (tr ("Filter rules by name or value"));
  search_->setPlaceholderText (tr ("Search rules…"));
  search_->setClearButtonEnabled (true);
  new_rule_->setObjectName (QStringLiteral ("decode_rule_new"));
  up_->setObjectName (QStringLiteral ("decode_rule_move_up"));
  up_->setAccessibleName (tr ("Move rule up"));
  up_->setToolTip (tr ("Move the selected rule earlier in priority order."));
  down_->setObjectName (QStringLiteral ("decode_rule_move_down"));
  down_->setAccessibleName (tr ("Move rule down"));
  down_->setToolTip (tr ("Move the selected rule later in priority order."));
  remove_->setObjectName (QStringLiteral ("decode_rule_delete"));
  remove_->setAccessibleName (tr ("Delete rule"));
  remove_->setToolTip (tr ("Delete the selected custom rule."));
  auto * toolbar = new QHBoxLayout;
  toolbar->addWidget (view_bar);
  toolbar->addWidget (search_, 1);
  preview_toggle_->setObjectName (QStringLiteral ("decode_rule_preview_toggle"));
  preview_toggle_->setText (tr ("Preview"));
  preview_toggle_->setToolTip (tr ("Show or hide the Band Activity preview"));
  preview_toggle_->setCheckable (true);
  toolbar->addWidget (preview_toggle_);
  layout->insertLayout (0, toolbar);
  auto const scope = tr ("Checkboxes toggle whole rules. Select a rule to edit its actions.");
  auto * hint = new QLabel {scope, this};
  hint->setWordWrap (true);
  layout->insertWidget (1, hint);
  list_->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
  list_->setAccessibleName (tr ("Decode rules"));
  list_->setAccessibleDescription (scope + " " + tr ("Drag or use Up and Down to reorder custom rules and built-in highlight colors."));
  list_->setObjectName (QStringLiteral ("decode_rule_list"));
  list_->setItemDelegate (new RuleListDelegate {list_});
  static_cast<RuleListWidget *> (list_)->on_reorder = [this] (QString const& source_id, int target_index, bool is_custom) {
    reorder_item (source_id, target_index, is_custom);
    list_->setFocus ();
  };
  sidebar_layout->addWidget (list_, 1);
  auto * rule_actions = new QHBoxLayout;
  rule_actions->setContentsMargins (0, 0, 0, 0);
  rule_actions->addWidget (new_rule_, 1);
  rule_actions->addWidget (remove_);
  sidebar_layout->addLayout (rule_actions);

  manage_->setParent (sidebar);
  manage_->setText (tr ("Manage"));
  manage_->setAccessibleName (tr ("Manage watchlists, station subdivisions, and built-in color presets"));
  manage_->setToolTip (tr ("Manage watchlists, station subdivisions, and built-in color presets."));
  manage_->setObjectName (QStringLiteral ("decode_rule_manage"));
  manage_->setPopupMode (QToolButton::InstantPopup);
  auto * manage_menu = new QMenu {manage_};
  manage_menu->setToolTipsVisible (true);
  auto * watchlists = manage_menu->addAction (tr ("Watchlists…"));
  watchlists->setObjectName (QStringLiteral ("decode_rule_watchlists"));
  connect (watchlists, &QAction::triggered, this, &DecodeRulesEditorWidget::edit_watchlists);
  auto * subdivisions = manage_menu->addAction (tr ("Station Subdivisions…"));
  subdivisions->setObjectName (QStringLiteral ("decode_rule_subdivisions"));
  connect (subdivisions, &QAction::triggered, this, &DecodeRulesEditorWidget::edit_subdivision_mappings);
  presets_separator_ = manage_menu->addSeparator ();
  presets_menu_ = manage_menu->addMenu (tr ("Built-in Color Presets"));
  presets_menu_->setObjectName (QStringLiteral ("decode_rule_color_presets"));
  setup_color_presets (presets_menu_);
  manage_->setMenu (manage_menu);
  update_color_presets_menu ();

  auto * rule_tools = new QHBoxLayout;
  rule_tools->setContentsMargins (0, 0, 0, 0);
  rule_tools->addWidget (up_);
  rule_tools->addWidget (down_);
  rule_tools->addWidget (manage_, 1);
  sidebar_layout->addLayout (rule_tools);
  splitter->addWidget (sidebar);

  auto * scroll = new QScrollArea {splitter};
  scroll->setMinimumWidth (320);
  scroll->setWidgetResizable (true);
  auto * content = new QWidget {scroll};
  auto * content_layout = new QVBoxLayout {content};
  content_layout->setContentsMargins (0, 0, 0, 0);
  content_layout->addWidget (detail_);
  content_layout->addWidget (builtin_detail_);
  content_layout->addStretch ();
  new QVBoxLayout {builtin_detail_};
  scroll->setWidget (content);
  splitter->addWidget (scroll);
  splitter->setStretchFactor (1, 1);
  splitter->setSizes ({255, 535});

  auto * detail_layout = new QVBoxLayout {detail_};
  detail_layout->setContentsMargins (0, 0, 0, 0);
  auto * name_row = new QHBoxLayout;
  auto * name_label = new QLabel {tr ("Rule &name"), detail_};
  name_label->setBuddy (name_);
  name_->setObjectName (QStringLiteral ("decode_rule_name"));
  name_->setMaxLength (128);
  enabled_->setObjectName (QStringLiteral ("decode_rule_enabled"));
  name_row->addWidget (name_label);
  name_row->addWidget (name_, 1);
  name_row->addWidget (enabled_);
  detail_layout->addLayout (name_row);

  auto * when = new QGroupBox {tr ("When"), detail_};
  auto * when_layout = new QVBoxLayout {when};
  logic_->setAccessibleName (tr ("Rule condition logic"));
  logic_->setObjectName (QStringLiteral ("decode_rule_logic"));
  add_logic_choices (logic_);
  when_layout->addWidget (logic_, 0, Qt::AlignLeft);
  auto * condition_rows = new QVBoxLayout {conditions_};
  condition_rows->setContentsMargins (0, 0, 0, 0);
  when_layout->addWidget (conditions_);
  auto * when_buttons = new WrappingRow;
  auto * add_condition = new QPushButton {tr ("Add Condition"), when};
  auto * add_group = new QPushButton {tr ("Add Group"), when};
  auto * add_exception = new QPushButton {tr ("Add Negation"), when};
  add_condition->setObjectName (QStringLiteral ("decode_rule_add_condition"));
  add_group->setObjectName (QStringLiteral ("decode_rule_add_group"));
  add_exception->setObjectName (QStringLiteral ("decode_rule_add_exception"));
  when_buttons->addWidget (add_condition);
  when_buttons->addWidget (add_group);
  when_buttons->addWidget (add_exception);
  when_layout->addLayout (when_buttons);
  detail_layout->addWidget (when);

  auto * then = new QGroupBox {tr ("Then"), detail_};
  auto * then_layout = new QVBoxLayout {then};
  auto * action_rows = new QVBoxLayout {actions_};
  action_rows->setContentsMargins (0, 0, 0, 0);
  then_layout->addWidget (actions_);
  add_action_->setObjectName (QStringLiteral ("decode_rule_add_action"));
  then_layout->addWidget (add_action_, 0, Qt::AlignLeft);
  custom_color_note_->setObjectName (QStringLiteral ("decode_rule_custom_theme_note"));
  custom_color_note_->setWordWrap (true);
  custom_color_note_->setVisible (false);
  then_layout->addWidget (custom_color_note_);
  visibility_scope_->setWordWrap (true);
  then_layout->addWidget (visibility_scope_);
  detail_layout->addWidget (then);
  detail_layout->addStretch ();

  auto * preview_panel = new QWidget {vertical_splitter};
  preview_panel->hide ();
  connect (preview_toggle_, &QToolButton::toggled, preview_panel, &QWidget::setVisible);
  connect (preview_toggle_, &QToolButton::clicked, this, [this] (bool checked) {
    preview_chosen_ = true;
    Q_EMIT preview_toggled (checked);
  });
  auto * preview_layout = new QVBoxLayout {preview_panel};
  preview_layout->setContentsMargins (0, 0, 0, 0);
  preview_layout->setSpacing (3);
  auto * sample_row = new QHBoxLayout;
  auto * sample_label = new QLabel {tr ("Preview &decode"), preview_panel};
  sample_label->setBuddy (sample_);
  sample_->setObjectName (QStringLiteral ("decode_rule_sample"));
  compact_combo (sample_, 12);
  sample_row->addWidget (sample_label);
  sample_row->addWidget (sample_, 1);
  show_hidden_colors_->setObjectName (QStringLiteral ("decode_rule_preview_show_hidden"));
  show_hidden_colors_->setVisible (false);
  sample_row->addWidget (show_hidden_colors_);
  preview_layout->addLayout (sample_row);
  preview_->setAccessibleName (tr ("Band Activity sample preview"));
  preview_->setObjectName (QStringLiteral ("decode_rule_preview"));
  preview_->setMinimumHeight (2 * preview_->fontMetrics ().lineSpacing () + 8);
  preview_->setTabChangesFocus (true);
  preview_layout->addWidget (preview_);
  vertical_splitter->addWidget (preview_panel);
  vertical_splitter->setStretchFactor (0, 3);
  vertical_splitter->setStretchFactor (1, 1);
  vertical_splitter->setSizes ({420, 150});

  validation_->setWordWrap (true);
  validation_->setTextFormat (Qt::PlainText);
  validation_->setVisible (false);
  layout->addWidget (validation_);

  connect (list_, &QListWidget::currentItemChanged, this, [this] { load_rule (); });
  connect (list_, &QListWidget::itemChanged, this, [this] (QListWidgetItem * item) { on_item_changed (item); });
  auto refresh_for_filter = [this] {
    auto const * selected = list_->currentItem ();
    rebuild_list (selected ? selected->data (RoleRuleId).toString () : QString {});
  };
#if QT_VERSION < QT_VERSION_CHECK (5, 15, 0)
  connect (view_, QOverload<int, bool>::of (&QButtonGroup::buttonToggled), this,
           [refresh_for_filter] (int, bool checked) { if (checked) refresh_for_filter (); });
#else
  connect (view_, &QButtonGroup::idToggled, this,
           [refresh_for_filter] (int, bool checked) { if (checked) refresh_for_filter (); });
#endif
  connect (search_, &QLineEdit::textChanged, this, refresh_for_filter);
  connect (new_rule_, &QPushButton::clicked, this, [this] {
    PolicyRule item;
    item.definition_.id_ = new_id ();
    item.definition_.name_ = tr ("New rule");
    item.definition_.mode_ = PatternMode::Structured;
    item.definition_.expression_ = new_expression (Kind::All);
    item.actions_ << new_action (Action::Background)
                  << PolicyAction {new_id (), Action::Foreground, ActionScope::Decode, QStringLiteral ("sender"), QColor {}};
    rules_ << item;
    {
      QSignalBlocker const search_blocker {search_};
      set_current_view (AllRules, false);
      search_->clear ();
    }
    rebuild_list (item.definition_.id_);
    name_->setFocus ();
    name_->selectAll ();
  });
  auto move = [this] (int direction) {
    if (!(direction < 0 ? up_ : down_)->isEnabled ()) return;
    auto const from = selected_rule ();
    auto const id = list_->currentItem ()->data (RoleRuleId).toString ();
    auto const target = from >= 0 ? adjacent_rule (direction)
      : builtin_items ().at (selected_builtin ()).color + direction;
    reorder_item (id, target, from >= 0);
    if (!(direction < 0 ? up_ : down_)->isEnabled ()) list_->setFocus ();
  };
  connect (up_, &QPushButton::clicked, this, [move] { move (-1); });
  connect (down_, &QPushButton::clicked, this, [move] { move (1); });
  connect (remove_, &QPushButton::clicked, this, [this] {
    auto const index = selected_rule ();
    if (index < 0) return;
    auto const title = rule_item_title (rules_.at (index));
    MessageBox confirm {MessageBox::Question, {}, MessageBox::Cancel, this};
    confirm.setTextFormat (Qt::PlainText);
    confirm.setText (tr ("Delete the custom rule \"%1\"?").arg (title));
    auto * discard = confirm.addButton (tr ("Delete"), MessageBox::DestructiveRole);
    confirm.setDefaultButton (MessageBox::Cancel);
    confirm.exec ();
    if (confirm.clickedButton () != discard) return;
    rules_.removeAt (index);
    rebuild_list (rules_.isEmpty () ? QString {} : rules_.at (std::min<qsizetype> (index, rules_.size () - 1)).definition_.id_);
    if (selected_rule () < 0) new_rule_->setFocus ();
    else list_->setFocus ();
  });
  connect (name_, &QLineEdit::textChanged, this, [this] (QString const& name) {
    rule ().definition_.name_ = name;
    update_rule ();
  });
  connect (enabled_, &QCheckBox::toggled, this, [this] (bool enabled) {
    rule ().definition_.enabled_ = enabled;
    update_rule ();
  });
  connect (logic_, qOverload<int> (&QComboBox::currentIndexChanged), this, [this] {
    rule ().definition_.expression_.kind_ = static_cast<Kind> (logic_->currentData ().toInt ());
    update_preview ();
  });
  connect (add_condition, &QPushButton::clicked, this, [this] { add_expression ({}, Kind::Predicate); });
  connect (add_group, &QPushButton::clicked, this, [this] { add_expression ({}, Kind::Any); });
  connect (add_exception, &QPushButton::clicked, this, [this] { add_expression ({}, Kind::Not); });
  connect (add_action_, &QPushButton::clicked, this, [this] {
    rule ().actions_ << new_action (Action::Notify);
    auto const group_number = build_action_groups (rule ().actions_).size ();
    update_rule_actions ();
    if (auto * action = actions_->findChild<QComboBox *> (QStringLiteral ("decode_rule_action_%1").arg (group_number)))
      action->setFocus ();
  });
  connect (sample_, qOverload<int> (&QComboBox::currentIndexChanged), this, [this] { update_preview (); });
  connect (show_hidden_colors_, &QCheckBox::toggled, this, [this] { update_preview (); });
  disable_auto_default (this);
  set_samples (std::move (samples));
  rebuild_list ({});
}

void DecodeRulesEditorWidget::update_color_presets_menu ()
{
  bool const visible = !builtins_.colors.isEmpty ();
  presets_separator_->setVisible (visible);
  auto * action = presets_menu_->menuAction ();
  action->setVisible (visible);
  action->setEnabled (!Theme::nightRendering ());
  action->setToolTip (Theme::nightRendering ()
    ? tr ("Night Red uses theme colors. Choose another interface theme to edit saved RGB colors.")
    : tr ("Apply a color palette to built-in highlight rules without changing enabled states or priority order."));
}

QList<PolicyRule> DecodeRulesEditorWidget::effective_rules () const
{
  QList<PolicyRule> result;
  result.reserve (rules_.size ());
  for (auto item : rules_)
    {
      QList<PolicyAction> valid_actions;
      for (auto const& action : item.actions_)
        if (!is_highlight (action.kind_) || action.color_.isValid ())
          valid_actions << action;
      if (!valid_actions.isEmpty ()) item.actions_ = std::move (valid_actions);
      result << std::move (item);
    }
  return result;
}

void DecodeRulesEditorWidget::reset (QList<PolicyRule> rules, BuiltinRuleSettings builtins,
                                     std::function<BuiltinRulePreview (BuiltinRuleSettings const&, EditorSample const&)> builtin_preview,
                                     bool audio_enabled, QFont decode_font)
{
  auto const * selected = list_->currentItem ();
  auto const previous_id = selected ? selected->data (RoleRuleId).toString () : QString {};
  rules_ = std::move (rules);
  for (auto& item : rules_) normalize_highlight_action_pairs (item.actions_);
  builtins_ = std::move (builtins);
  remembered_builtins_.clear ();
  invalid_wanted_drafts_.clear ();
  builtin_preview_ = std::move (builtin_preview);
  audio_enabled_ = audio_enabled;
  decode_font_ = decode_font == QFont {} ? QFontDatabase::systemFont (QFontDatabase::FixedFont) : decode_font;
  update_color_presets_menu ();
  rebuild_list (previous_id);
}

void DecodeRulesEditorWidget::release_samples ()
{
  // Recent samples retain immutable logbook snapshots until the editing session ends.
  QSignalBlocker const blocker {sample_};
  sample_->clear ();
  samples_.clear ();
}

void DecodeRulesEditorWidget::set_samples (QList<EditorSample> samples)
{
  auto const previous_label = sample_->currentText ();
  samples_ = std::move (samples);
  append_default_examples (samples_);
  {
    QSignalBlocker const blocker {sample_};
    sample_->clear ();
    for (auto const& sample : samples_) sample_->addItem (sample.label);
    auto const restored = previous_label.isEmpty () ? -1 : sample_->findText (previous_label);
    sample_->setCurrentIndex (restored >= 0 ? restored : 0);
  }
  update_preview ();
}

void DecodeRulesEditorWidget::set_builtin_preview (
  std::function<BuiltinRulePreview (BuiltinRuleSettings const&, EditorSample const&)> builtin_preview)
{
  builtin_preview_ = std::move (builtin_preview);
  update_preview ();
}

void DecodeRulesEditorWidget::set_preview_visible (bool visible)
{
  preview_chosen_ = true;
  preview_toggle_->setChecked (visible);
}

void DecodeRulesEditorWidget::resizeEvent (QResizeEvent * event)
{
  QWidget::resizeEvent (event);
  // Leave room for the toolbar, editing controls and several rows of rules.
  if (!preview_chosen_)
    preview_toggle_->setChecked (height () >= preview_->parentWidget ()->minimumSizeHint ().height ()
                                 + 21 * fontMetrics ().lineSpacing ());
}

void DecodeRulesEditorWidget::set_audio_enabled (bool enabled)
{
  if (audio_enabled_ == enabled) return;
  audio_enabled_ = enabled;
  update_preview ();
}

void DecodeRulesEditorWidget::set_decode_font (QFont const& decode_font)
{
  auto const resolved = decode_font == QFont {} ? QFontDatabase::systemFont (QFontDatabase::FixedFont) : decode_font;
  if (decode_font_ == resolved) return;
  decode_font_ = resolved;
  load_rule ();
}

void DecodeRulesEditorWidget::refresh_theme ()
{
  update_color_presets_menu ();
  auto const * selected = list_->currentItem ();
  rebuild_list (selected ? selected->data (RoleRuleId).toString () : QString {});
}

int DecodeRulesEditorWidget::current_view () const
{
  auto const id = view_->checkedId ();
  return id >= 0 ? id : AllRules;
}

void DecodeRulesEditorWidget::set_current_view (int view, bool emit_refresh)
{
  auto * button = view_->button (view);
  if (!button) return;
  if (!emit_refresh)
    {
      QSignalBlocker const blocker {view_};
      button->setChecked (true);
      return;
    }
  button->setChecked (true);
}

void DecodeRulesEditorWidget::select_filters_view ()
{
  set_current_view (Filters);
}

void DecodeRulesEditorWidget::focus_initial_control ()
{
  if (list_->count () == 0) new_rule_->setFocus ();
  else list_->setFocus ();
}

int DecodeRulesEditorWidget::selected_rule () const
{
  auto const * item = list_->currentItem ();
  if (!item || !item->flags ().testFlag (Qt::ItemIsSelectable)) return -1;
  auto const index = item->data (RoleRuleIndex).toInt ();
  return index >= 0 && index < rules_.size () ? index : -1;
}

int DecodeRulesEditorWidget::adjacent_rule (int direction) const
{
  auto const selected = selected_rule ();
  if (selected < 0) return -1;
  auto const query = search_->text ().trimmed ();
  for (int index = selected + direction; index >= 0 && index < rules_.size (); index += direction)
    if (matches_view (rules_.at (index), current_view ()) && matches_search (rules_.at (index), query))
      return index;
  return -1;
}

int DecodeRulesEditorWidget::selected_builtin () const
{
  auto const * item = list_->currentItem ();
  return item && item->flags ().testFlag (Qt::ItemIsSelectable) ? item->data (RoleBuiltinIndex).toInt () : -1;
}

PolicyRule& DecodeRulesEditorWidget::rule ()
{
  return rules_[selected_rule ()];
}

Expression& DecodeRulesEditorWidget::expression (Path const& path)
{
  auto * node = &rule ().definition_.expression_;
  for (auto index : path) node = &node->children_[index];
  return *node;
}

bool DecodeRulesEditorWidget::matches_search (PolicyRule const& item_rule, QString const& query) const
{
  if (query.isEmpty ()) return true;
  return rule_item_text (item_rule).contains (query, Qt::CaseInsensitive)
    || expression_contains_text (item_rule.definition_.expression_, query);
}

bool DecodeRulesEditorWidget::matches_search (BuiltinItem const& entry, QString const& query) const
{
  if (query.isEmpty ()) return true;
  if (builtin_item_text (entry).contains (query, Qt::CaseInsensitive)
      || entry.title.contains (query, Qt::CaseInsensitive)
      || entry.description.contains (query, Qt::CaseInsensitive))
    return true;
  for (auto const& toggle : entry.toggles)
    if (toggle.label.contains (query, Qt::CaseInsensitive)) return true;
  if (entry.input == BuiltinItem::Keywords)
    {
      if (QStringLiteral ("scope wait pounce automatic sending callsign").contains (query, Qt::CaseInsensitive))
        return true;
      for (auto const& value : builtins_.entries (entry.value_key))
        if (value.contains (query, Qt::CaseInsensitive)) return true;
    }
  if ((entry.input == BuiltinItem::WantedList || entry.input == BuiltinItem::Territory)
      && builtins_.text (entry.value_key).contains (query, Qt::CaseInsensitive))
    return true;
  return false;
}

void DecodeRulesEditorWidget::populate_rule_item (QListWidgetItem * item, int index) const
{
  auto const& item_rule = rules_.at (index);
  auto const groups = build_action_groups (item_rule.actions_);
  auto const highlight_group = std::find_if (groups.cbegin (), groups.cend (), [&item_rule] (ActionGroup const& group) {
    if (!group.is_highlight_group) return false;
    auto const bg_valid = group.bg_index >= 0 && item_rule.actions_.at (group.bg_index).color_.isValid ();
    auto const fg_valid = group.fg_index >= 0 && item_rule.actions_.at (group.fg_index).color_.isValid ();
    return bg_valid || fg_valid;
  });
  QColor authored_bg;
  QColor authored_fg;
  if (highlight_group != groups.cend ())
    {
      if (highlight_group->bg_index >= 0) authored_bg = item_rule.actions_.at (highlight_group->bg_index).color_;
      if (highlight_group->fg_index >= 0) authored_fg = item_rule.actions_.at (highlight_group->fg_index).color_;
    }
  bool const has_swatch = authored_bg.isValid () || authored_fg.isValid ();
  item->setText (rule_item_text (item_rule));
  item->setData (RoleRuleIndex, index);
  item->setData (RoleBuiltinIndex, -1);
  item->setData (RoleRuleId, item_rule.definition_.id_);
  item->setData (RoleSectionHeader, false);
  item->setData (RoleTitle, rule_item_title (item_rule));
  item->setData (RoleBadges, rule_action_labels (item_rule, !has_swatch));
  item->setData (RoleHasSwatch, has_swatch);
  item->setData (RoleSwatchActive, has_swatch && item_rule.definition_.enabled_);
  if (has_swatch)
    {
      auto const rendered = Theme::renderText ({{authored_bg, authored_fg}});
      item->setData (RoleSwatchBg, rendered.background);
      item->setData (RoleSwatchFg, Theme::effectiveForeground (rendered.background, rendered.foreground));
    }
  else
    {
      item->setData (RoleSwatchBg, QColor {});
      item->setData (RoleSwatchFg, QColor {});
    }
  item->setData (RoleColorIndex, -1);
  item->setData (RoleRuleEnabled, item_rule.definition_.enabled_);
  auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
  if (rules_.size () > 1 && search_->text ().trimmed ().isEmpty ()) flags |= Qt::ItemIsDragEnabled;
  item->setFlags (flags);
  item->setCheckState (item_rule.definition_.enabled_ ? Qt::Checked : Qt::Unchecked);
}

void DecodeRulesEditorWidget::populate_builtin_item (QListWidgetItem * item, int index, BuiltinItem const& entry) const
{
  bool highlighted = entry.color >= 0 && builtins_.colors.at (entry.color).enabled_;
  bool alerted = false;
  bool filtered = false;
  for (auto const& toggle : entry.toggles)
    if (!toggle.modifier && builtins_.enabled (toggle.key))
      {
        highlighted |= toggle.view == Highlights;
        alerted |= toggle.view == Alerts && (!toggle.prerequisite || builtins_.enabled (QLatin1String (toggle.prerequisite)));
        filtered |= toggle.view == Filters;
      }

  bool const has_swatch = entry.color >= 0 || entry.swatch_role.has_value ();
  QColor swatch_bg;
  QColor swatch_fg;
  if (entry.color >= 0)
    {
      auto const colors = Theme::renderText (DecodeHighlightingModel::presentation (builtins_.colors.at (entry.color)));
      swatch_bg = colors.background;
      swatch_fg = Theme::effectiveForeground (colors.background, colors.foreground);
    }
  else if (entry.swatch_role)
    {
      auto const colors = Theme::renderText ({{}, entry.swatch_role});
      swatch_bg = colors.background;
      swatch_fg = Theme::effectiveForeground (colors.background, colors.foreground);
    }

  QStringList badges;
  if (highlighted && !has_swatch) badges << tr ("Highlight");
  if (alerted) badges << tr ("Alert");
  if (filtered) badges << (entry.id == QLatin1String ("Pass") ? tr ("Pass") : tr ("Filter"));
  if (!highlighted && !alerted && !filtered) badges << tr ("Off");

  bool const active = builtin_is_active (entry);
  bool const checkable = entry.checkable
    && (entry.id != QLatin1String ("Continents") || active || remembered_builtins_.contains (entry.id));
  auto const view = current_view ();
  bool const can_drag_color = entry.color >= 0 && builtins_.colors.size () > 1
    && (view == AllRules || view == Highlights) && search_->text ().trimmed ().isEmpty ();

  item->setText (builtin_item_text (entry));
  item->setData (RoleRuleIndex, -1);
  item->setData (RoleBuiltinIndex, index);
  item->setData (RoleRuleId, entry.id);
  item->setData (RoleSectionHeader, false);
  item->setData (RoleTitle, builtin_item_title (entry));
  item->setData (RoleBadges, badges);
  item->setData (RoleHasSwatch, has_swatch);
  item->setData (RoleSwatchActive, highlighted);
  item->setData (RoleSwatchBg, swatch_bg);
  item->setData (RoleSwatchFg, swatch_fg);
  item->setData (RoleColorIndex, entry.color);
  item->setData (RoleRuleEnabled, checkable ? active : false);
  Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
  if (checkable) flags |= Qt::ItemIsUserCheckable;
  if (can_drag_color) flags |= Qt::ItemIsDragEnabled;
  item->setFlags (flags);
  if (checkable) item->setCheckState (active ? Qt::Checked : Qt::Unchecked);
  else item->setData (Qt::CheckStateRole, QVariant {});
}

void DecodeRulesEditorWidget::on_item_changed (QListWidgetItem * item)
{
  if (!item || !item->flags ().testFlag (Qt::ItemIsUserCheckable)) return;
  bool const checked = item->checkState () == Qt::Checked;
  int const rule_index = item->data (RoleRuleIndex).toInt ();
  bool const is_current = (item == list_->currentItem ());
  if (rule_index >= 0)
    {
      if (rules_.at (rule_index).definition_.enabled_ == checked) return;
      rules_[rule_index].definition_.enabled_ = checked;
      {
        QSignalBlocker const blocker {list_};
        populate_rule_item (item, rule_index);
      }
      if (is_current)
        {
          QSignalBlocker const block_enabled {enabled_};
          enabled_->setChecked (checked);
        }
      update_preview ();
      return;
    }

  int const builtin_index = item->data (RoleBuiltinIndex).toInt ();
  if (builtin_index < 0) return;
  auto const builtins = builtin_items ();
  if (builtin_index >= builtins.size ()) return;
  auto const& entry = builtins.at (builtin_index);
  if (builtin_is_active (entry) == checked) return;

  if (!checked)
    {
      RememberedBuiltin snapshot;
      if (entry.color >= 0 && builtins_.colors.at (entry.color).enabled_)
        {
          snapshot.highlight_color = true;
          builtins_.colors[entry.color].enabled_ = false;
        }
      for (auto const& toggle : entry.toggles)
        {
          if (toggle.modifier || toggle.prerequisite) continue;
          if (builtins_.enabled (toggle.key))
            {
              snapshot.toggles << toggle.key;
              builtins_.options.insert (toggle.key, false);
            }
        }
      if (snapshot.highlight_color || !snapshot.toggles.isEmpty ())
        remembered_builtins_.insert (entry.id, std::move (snapshot));
    }
  else
    {
      auto const remembered = remembered_builtins_.value (entry.id);
      if (remembered.highlight_color || !remembered.toggles.isEmpty ())
        {
          if (entry.color >= 0 && remembered.highlight_color)
            builtins_.colors[entry.color].enabled_ = true;
          for (auto const& key : remembered.toggles)
            builtins_.options.insert (key, true);
        }
      else if (entry.id == QLatin1String ("Continents"))
        {
          // Avoid silently hiding all seven continents when none have been chosen yet.
          {
            QSignalBlocker const blocker {list_};
            populate_builtin_item (item, builtin_index, entry);
          }
          list_->setCurrentItem (item);
          return;
        }
      else if (entry.color >= 0)
        {
          if (current_view () == Alerts && !entry.toggles.isEmpty ())
            builtins_.options.insert (entry.toggles.first ().key, true);
          else
            builtins_.colors[entry.color].enabled_ = true;
        }
      else
        {
          auto const view = current_view ();
          auto pick = [&] (bool match_view) -> QString {
            for (auto const& toggle : entry.toggles)
              if (!toggle.modifier && !toggle.prerequisite && (!match_view || toggle.view == view))
                return toggle.key;
            return {};
          };
          auto const chosen = view == AllRules ? pick (false) : pick (true);
          auto const fallback = chosen.isEmpty () ? pick (false) : chosen;
          if (!fallback.isEmpty ()) builtins_.options.insert (fallback, true);
          if (entry.id == QLatin1String ("DXCallGrid") && fallback == QLatin1String ("highlight_DXcall"))
            builtins_.options.insert (QStringLiteral ("highlight_DXgrid"), true);
        }
    }

  {
    QSignalBlocker const blocker {list_};
    populate_builtin_item (item, builtin_index, entry);
  }
  if (is_current)
    {
      bool const list_had_focus = list_->hasFocus ();
      clear_rows (builtin_detail_);
      build_builtin (entry);
      if (list_had_focus) list_->setFocus ();
    }
  update_preview ();
}

void DecodeRulesEditorWidget::reorder_item (QString const& source_id, int target_index, bool is_custom)
{
  if (is_custom)
    {
      auto const it = std::find_if (rules_.cbegin (), rules_.cend (), [&source_id] (PolicyRule const& r) {
        return r.definition_.id_ == source_id;
      });
      if (it == rules_.cend ()) return;
      int const from = static_cast<int> (std::distance (rules_.cbegin (), it));
      if (target_index < 0 || target_index >= rules_.size () || from == target_index) return;
      rules_.move (from, target_index);
    }
  else
    {
      auto const builtins = builtin_items ();
      auto const it = std::find_if (builtins.cbegin (), builtins.cend (), [&source_id] (BuiltinItem const& b) {
        return b.id == source_id;
      });
      if (it == builtins.cend () || it->color < 0) return;
      int const from = it->color;
      if (target_index < 0 || target_index >= builtins_.colors.size () || from == target_index) return;
      builtins_.colors.move (from, target_index);
    }
  rebuild_list (source_id);
}

void DecodeRulesEditorWidget::rebuild_list (QString const& selected_id)
{
  {
    QSignalBlocker const blocker {list_};
    list_->clear ();
    QListWidgetItem * selected {nullptr};
    auto const view = current_view ();
    auto const query = search_->text ().trimmed ();
    auto add_heading = [&] (QString const& title) {
      auto * heading = new QListWidgetItem {title, list_};
      heading->setFlags (Qt::ItemIsEnabled);
      heading->setData (RoleSectionHeader, true);
      heading->setData (RoleRuleIndex, -1);
      heading->setData (RoleBuiltinIndex, -1);
      heading->setData (RoleColorIndex, -1);
      return heading;
    };
    QListWidgetItem * custom_heading {nullptr};
    for (int index = 0; index < rules_.size (); ++index)
      {
        auto const& item_rule = rules_.at (index);
        if (!matches_view (item_rule, view) || !matches_search (item_rule, query)) continue;
        if (!custom_heading) custom_heading = add_heading (tr ("Custom rules"));
        auto * item = new QListWidgetItem {list_};
        populate_rule_item (item, index);
        if (item_rule.definition_.id_ == selected_id) selected = item;
      }
    auto const builtins = builtin_items ();
    auto add_section = [&] (Section section, QString const& title) {
      QListWidgetItem * heading {nullptr};
      for (int index = 0; index < builtins.size (); ++index)
        {
          auto const& entry = builtins.at (index);
          if (entry.section != section || !matches_search (entry, query)
              || (view != AllRules && !(view == Highlights && entry.color >= 0)
                  && std::none_of (entry.toggles.cbegin (), entry.toggles.cend (), [view] (BuiltinToggle const& toggle) {
                    return !toggle.modifier && toggle.view == view;
                  }))) continue;
          if (!heading) heading = add_heading (title);
          auto * item = new QListWidgetItem {list_};
          populate_builtin_item (item, index, entry);
          if (entry.id == selected_id) selected = item;
        }
    };
    add_section (Section::CallLists, tr ("Call lists"));
    add_section (Section::StationStatus, tr ("Station status"));
    add_section (Section::Locations, tr ("Locations"));
    add_section (Section::Classifications, tr ("Built-in highlights & alerts"));
    for (int row = 0; !selected && row < list_->count (); ++row)
      if (list_->item (row)->flags ().testFlag (Qt::ItemIsSelectable)) selected = list_->item (row);
    list_->setCurrentItem (selected);
  }
  load_rule ();
}

void DecodeRulesEditorWidget::load_rule ()
{
  auto const selected = selected_rule ();
  auto const builtin = selected_builtin ();
  auto const builtins = builtin_items ();
  auto const color = builtin >= 0 ? builtins.at (builtin).color : -1;
  auto const view = current_view ();
  auto const searching = !search_->text ().trimmed ().isEmpty ();
  auto const can_move_color = !searching && (view == AllRules || view == Highlights) && color >= 0;
  up_->setEnabled (selected >= 0 ? adjacent_rule (-1) >= 0 : can_move_color && color > 0);
  down_->setEnabled (selected >= 0 ? adjacent_rule (1) >= 0 : can_move_color && color + 1 < builtins_.colors.size ());
  remove_->setEnabled (selected >= 0);
  new_rule_->setEnabled (rules_.size () < PolicySet::maximum_rules);
  clear_rows (conditions_);
  clear_rows (actions_);
  clear_rows (builtin_detail_);
  detail_->setVisible (selected >= 0);
  builtin_detail_->setVisible (builtin >= 0);
  if (selected >= 0)
    {
      auto const& definition = rules_.at (selected).definition_;
      QSignalBlocker const block_name {name_};
      QSignalBlocker const block_enabled {enabled_};
      QSignalBlocker const block_logic {logic_};
      name_->setText (definition.name_);
      enabled_->setChecked (definition.enabled_);
      logic_->setCurrentIndex (logic_->findData (static_cast<int> (definition.expression_.kind_)));
      build_conditions ();
      build_actions ();
    }
  if (builtin >= 0) build_builtin (builtins.at (builtin));
  update_preview ();
}

void DecodeRulesEditorWidget::update_rule ()
{
  auto const selected = selected_rule ();
  if (selected >= 0 && list_->currentItem ())
    {
      QSignalBlocker const blocker {list_};
      populate_rule_item (list_->currentItem (), selected);
    }
  update_preview ();
}

auto DecodeRulesEditorWidget::builtin_items () const -> QList<BuiltinItem>
{
  if (builtins_.options.isEmpty () && builtins_.colors.isEmpty ()) return {};

  auto const hide = tr ("Hide decodes and filter automatic selection");
  auto const automatic = tr ("Exclude from automatic station selection");
  auto const highlight = tr ("Highlight sender");
  auto const wanted = tr ("Play Wanted alert");
  auto const play_alert = tr ("Play alert");
  auto const wanted_list_desc = tr ("Matches listed callsigns, 4-character grids, directional CQs, and callsign prefixes (minus any excluded prefixes). Highlighting and Wanted alerts work independently.");
  QList<BuiltinItem> items {
    {Section::CallLists, QStringLiteral ("Blacklist"), tr ("Blacklist"), tr ("Blacklist takes priority over Whitelist when a decode matches both lists."),
     {{QStringLiteral ("Blacklisted"), tr ("Filter matching decodes"), Filters}}, QStringLiteral ("Blacklist"), BuiltinItem::Keywords},
    {Section::CallLists, QStringLiteral ("Whitelist"), tr ("Whitelist"), tr ("Only matching messages pass the Whitelist filter. Highlighting and Wanted alerts independently match entries within the sending callsign."),
     {{QStringLiteral ("Whitelisted"), tr ("Filter non-matching decodes"), Filters}, {QStringLiteral ("HighlightWhitelistEntries"), highlight, Highlights},
      {QStringLiteral ("WantedWhitelist"), wanted, Alerts}}, QStringLiteral ("Whitelist"), BuiltinItem::Keywords, -1, Theme::Text::Whitelist},
    {Section::CallLists, QStringLiteral ("Pass"), tr ("Always Pass"), tr ("In normal operating activity, a matching entry passes the Blacklist, Whitelist, territory, continent, and worked-before-on-band filters."),
     {{QStringLiteral ("AlwaysPass"), tr ("Pass matching decodes"), Filters}}, QStringLiteral ("Pass"), BuiltinItem::Keywords},
    {Section::CallLists, QStringLiteral ("HighlightBlue"), tr ("Highlight blue"), wanted_list_desc,
     {{QStringLiteral ("HighlightBlue"), tr ("Highlight matching text in blue"), Highlights},
      {QStringLiteral ("WantedBlue"), wanted, Alerts}}, QStringLiteral ("HighlightBlueCallsigns"), BuiltinItem::WantedList, -1, Theme::Text::GridMatch},
    {Section::CallLists, QStringLiteral ("HighlightOrange"), tr ("Highlight orange"), wanted_list_desc,
     {{QStringLiteral ("HighlightOrange"), tr ("Highlight matching text in orange"), Highlights},
      {QStringLiteral ("WantedOrange"), wanted, Alerts}}, QStringLiteral ("HighlightOrangeCallsigns"), BuiltinItem::WantedList, -1, Theme::Text::Match},
    {Section::StationStatus, QStringLiteral ("DXCallGrid"), tr ("DX Call and DX Grid"), tr ("Matches the selected DX callsign or the first four characters of its grid while Wait & Pounce is off."),
     {{QStringLiteral ("highlight_DXcall"), tr ("Highlight DX Call in message"), Highlights},
      {QStringLiteral ("highlight_DXgrid"), tr ("Highlight DX Grid in message"), Highlights},
      {QStringLiteral ("alert_DXcall"), tr ("Play DX Call alert"), Alerts}}, {}, BuiltinItem::None, -1, Theme::Text::DxCall},
    {Section::StationStatus, QStringLiteral ("alert_QSYmessage"), tr ("QSY message received"), tr ("Applies to incoming QSY requests."),
     {{QStringLiteral ("alert_QSYmessage"), play_alert, Alerts}}},
    {Section::StationStatus, QStringLiteral ("WorkedBefore"), tr ("Worked Before on Band"),
     tr ("Matches stations worked on this band. BP bypasses the automatic exclusion for Wait & Pounce, CQ replies and Best S+P."),
     {{QStringLiteral ("HideB4"), hide, Filters}, {QStringLiteral ("HighlightB4"), highlight, Highlights},
      {QStringLiteral ("IgnoreB4"), automatic, Filters}}, {}, BuiltinItem::None, -1, Theme::Text::Worked},
    {Section::StationStatus, QStringLiteral ("WorkedToday"), tr ("Worked Today"),
     tr ("Matches stations worked on the selected UTC days. Automatic exclusion applies to Wait & Pounce, CQ replies and Best S+P even with BP on."),
     {{QStringLiteral ("HideToday"), hide, Filters}, {QStringLiteral ("HighlightToday"), highlight, Highlights},
      {QStringLiteral ("IgnoreToday"), automatic, Filters}, {QStringLiteral ("TwoDays"), tr ("Include yesterday (UTC)"), Filters, nullptr, true}},
     {}, BuiltinItem::None, -1, Theme::Text::Ignored},
    {Section::StationStatus, QStringLiteral ("Ignored"), tr ("Ignore List"),
     tr ("Manage the Ignore List in the main window. Automatic exclusion applies to Wait & Pounce, CQ replies and Best S+P even with BP on. Wait & Reply/Call also checks base callsigns in normal operation."),
     {{QStringLiteral ("HideIgnored"), hide, Filters}, {QStringLiteral ("HighlightIgnored"), highlight, Highlights},
      {QStringLiteral ("IgnoreIgnored"), automatic, Filters}}, {}, BuiltinItem::None, -1, Theme::Text::Blocked},
    {Section::StationStatus, QStringLiteral ("KeepCallersVisible"), tr ("Keep callers visible"),
     tr ("Keep messages addressed to your callsign in Band Activity during normal operation. Blacklist and Whitelist blocks still apply when filtering Band Activity. Hidden Ignore List entries stay hidden."),
     {{QStringLiteral ("KeepCallersVisible"), tr ("Keep callers visible in Band Activity"), Filters}}},
  };

  for (int number = 1; number <= 4; ++number)
    {
      auto const key = QStringLiteral ("Territory%1").arg (number);
      items << BuiltinItem {Section::Locations, key, tr ("Territory %1").arg (number),
                            tr ("Matches text within the sending station's abbreviated country name, using the selected DXCC or WAE view."),
                            {{QStringLiteral ("Hide") + key, hide, Filters},
                             {QStringLiteral ("Highlight") + key, highlight, Highlights}}, key, BuiltinItem::Territory, -1, Theme::Text::Territory};
    }

  QList<BuiltinToggle> continent_toggles;
  for (auto const& continent : continent_entries)
    continent_toggles << BuiltinToggle {QStringLiteral ("Hide") + QLatin1String {continent.code}, tr (continent.label), Filters};
  items << BuiltinItem {Section::Locations, QStringLiteral ("Continents"), tr ("Continents"),
                        tr ("Select one or more continents to filter stations from those continents."),
                        std::move (continent_toggles)};

  auto add_classification = [&] (Highlight type, int index) {
    auto const sound = DecodeRules::builtin_alert_key (type);
    if (index < 0 && sound.isEmpty ()) return;
    auto const key = QStringLiteral ("color-%1").arg (static_cast<int> (type));
    auto const name = DecodeHighlightingModel::highlight_name (type);
    BuiltinItem item {Section::Classifications, key, name, tr ("Applies when WSJT-X classifies a message as %1.").arg (name),
                      {}, {}, BuiltinItem::None, index};
    if (!sound.isEmpty ()) item.toggles << BuiltinToggle {sound, tr ("Play %1 alert").arg (name), Alerts};
    items << item;
  };
  for (int index = 0; index < builtins_.colors.size (); ++index)
    add_classification (builtins_.colors.at (index).type_, index);

  // Older profiles may have removed a color while retaining its independent alert.
  auto const types = QMetaEnum::fromType<Highlight> ();
  for (int i = 0; i < types.keyCount (); ++i)
    {
      auto const type = static_cast<Highlight> (types.value (i));
      if (std::none_of (builtins_.colors.cbegin (), builtins_.colors.cend (),
                        [type] (auto const& color) {return color.type_ == type;}))
        add_classification (type, -1);
    }
  return items;
}

bool DecodeRulesEditorWidget::builtin_is_active (BuiltinItem const& entry) const
{
  if (entry.color >= 0 && builtins_.colors.at (entry.color).enabled_) return true;
  for (auto const& toggle : entry.toggles)
    if (!toggle.modifier && builtins_.enabled (toggle.key)
        && (!toggle.prerequisite || builtins_.enabled (QLatin1String (toggle.prerequisite))))
      return true;
  return false;
}

QString DecodeRulesEditorWidget::builtin_item_title (BuiltinItem const& entry) const
{
  if (entry.input == BuiltinItem::Territory)
    {
      auto const territory = builtins_.text (entry.value_key);
      return territory.isEmpty () ? entry.title : tr ("%1 (%2)").arg (entry.title, territory);
    }
  if (entry.id == QLatin1String ("Continents"))
    {
      QStringList active_codes;
      for (auto const& continent : continent_entries)
        if (builtins_.enabled (QStringLiteral ("Hide") + QLatin1String {continent.code}))
          active_codes << QLatin1String {continent.code};
      return active_codes.isEmpty () ? entry.title : tr ("%1 (%2)").arg (entry.title, active_codes.join (QStringLiteral (", ")));
    }
  return entry.title;
}

QString DecodeRulesEditorWidget::builtin_item_text (BuiltinItem const& entry) const
{
  bool highlighted = entry.color >= 0 && builtins_.colors.at (entry.color).enabled_;
  bool alerted = false;
  bool filtered = false;
  for (auto const& toggle : entry.toggles)
    if (!toggle.modifier && builtins_.enabled (toggle.key))
      {
        highlighted |= toggle.view == Highlights;
        alerted |= toggle.view == Alerts && (!toggle.prerequisite || builtins_.enabled (QLatin1String (toggle.prerequisite)));
        filtered |= toggle.view == Filters;
      }
  QStringList labels;
  if (highlighted) labels << tr ("Highlight");
  if (alerted) labels << tr ("Alert");
  if (filtered) labels << tr ("Filter");
  if (labels.isEmpty ()) labels << tr ("Off");
  return builtin_item_title (entry) + QStringLiteral (" · ") + labels.join (QStringLiteral (" · "));
}

void DecodeRulesEditorWidget::update_builtin ()
{
  auto const selected = selected_builtin ();
  if (selected < 0) return;
  auto const builtins = builtin_items ();
  if (selected < builtins.size () && list_->currentItem ())
    {
      QSignalBlocker const blocker {list_};
      populate_builtin_item (list_->currentItem (), selected, builtins.at (selected));
    }
  update_preview ();
}

void DecodeRulesEditorWidget::edit_watchlists ()
{
  QDialog dialog {this};
  dialog.setObjectName (QStringLiteral ("decode_rule_watchlist_manager"));
  dialog.setWindowTitle (tr ("Watchlists"));
  auto draft = builtins_.watchlists;
  auto * layout = new QVBoxLayout {&dialog};
  auto * list = new QListWidget {&dialog};
  list->setAccessibleName (tr ("Profile watchlists"));
  layout->addWidget (list);
  auto * controls = new QHBoxLayout;
  auto * add = new QPushButton {tr ("Add Watchlist"), &dialog};
  add->setObjectName (QStringLiteral ("decode_rule_watchlist_add"));
  auto * edit = new QPushButton {tr ("Edit Watchlist"), &dialog};
  auto * remove = new QPushButton {tr ("Delete Watchlist"), &dialog};
  remove->setObjectName (QStringLiteral ("decode_rule_watchlist_delete"));
  controls->addWidget (add);
  controls->addWidget (edit);
  controls->addWidget (remove);
  layout->addLayout (controls);
  auto * dependencies = new QPlainTextEdit {&dialog};
  dependencies->setObjectName (QStringLiteral ("decode_rule_watchlist_dependencies"));
  dependencies->setReadOnly (true);
  dependencies->hide ();
  layout->addWidget (dependencies);
  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  layout->addWidget (buttons);
  auto refresh = [&] (int row) {
    list->clear ();
    for (auto const& item : draft) list->addItem (item.name_);
    list->setCurrentRow (row);
    add->setEnabled (draft.size () < 128);
    edit->setEnabled (list->currentRow () >= 0);
    remove->setEnabled (list->currentRow () >= 0);
  };
  connect (list, &QListWidget::currentRowChanged, &dialog, [=] (int row) {
    dependencies->hide ();
    edit->setEnabled (row >= 0);
    remove->setEnabled (row >= 0);
  });
  connect (add, &QPushButton::clicked, &dialog, [&] {
    Watchlist item;
    item.id_ = new_id ();
    if (!edit_watchlist (&dialog, draft, item)) return;
    draft << std::move (item);
    refresh (static_cast<int> (draft.size ()) - 1);
  });
  auto edit_selected = [&] {
    auto const row = list->currentRow ();
    if (row >= 0 && edit_watchlist (&dialog, draft, draft[row])) refresh (row);
  };
  connect (edit, &QPushButton::clicked, &dialog, edit_selected);
  connect (list, &QListWidget::itemDoubleClicked, &dialog, edit_selected);
  connect (remove, &QPushButton::clicked, &dialog, [&] {
    auto const row = list->currentRow ();
    if (row < 0) return;
    QStringList users;
    for (auto const& rule : std::as_const (rules_))
      if (referenced_watchlists (rule).contains (draft.at (row).id_))
        users << rule_item_title (rule);
    if (!users.isEmpty ())
      {
        dependencies->setPlainText (tr ("To delete this watchlist, change or remove its condition in these rules, including disabled rules:")
                                    + QLatin1Char ('\n') + users.join (QLatin1Char ('\n')));
        dependencies->show ();
        return;
      }
    draft.removeAt (row);
    refresh (std::min (row, static_cast<int> (draft.size ()) - 1));
  });
  connect (buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  refresh (0);
  disable_auto_default (&dialog);
  if (dialog.exec () != QDialog::Accepted) return;
  builtins_.watchlists = std::move (draft);
  if (selected_rule () >= 0) build_conditions ();
  update_preview ();
}

void DecodeRulesEditorWidget::edit_subdivision_mappings ()
{
  QDialog dialog {this};
  dialog.setWindowTitle (tr ("Station Subdivisions"));
  auto * layout = new QVBoxLayout {&dialog};
  auto * label = new QLabel {tr ("Full callsign, ADIF DXCC code:subdivision and UTC expiry, one entry per line."), &dialog};
  label->setWordWrap (true);
  layout->addWidget (label);
  QStringList lines;
  for (auto const& mapping : builtins_.subdivisions)
    lines << mapping.callsign_ + QLatin1Char (' ') + mapping.subdivision_.key () + QLatin1Char (' ') + utc_text (mapping.expires_);
  auto * entries = new QPlainTextEdit {lines.join (QLatin1Char ('\n')), &dialog};
  entries->setAccessibleName (tr ("Station subdivision entries"));
  entries->setTabChangesFocus (true);
  entries->setPlaceholderText (QStringLiteral ("K1ABC 291:MA 2027-01-01T00:00:00Z\nVE3ABC 1:ON 2027-01-01T00:00:00Z"));
  label->setBuddy (entries);
  layout->addWidget (entries);
  auto * error = new QLabel {&dialog};
  error->setTextFormat (Qt::PlainText);
  error->setWordWrap (true);
  layout->addWidget (error);
  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  layout->addWidget (buttons);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect (buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    QList<SubdivisionMapping> draft;
    static QRegularExpression const whitespace {QStringLiteral (R"(\s+)")};
    for (auto const& line : entries->toPlainText ().split (QLatin1Char ('\n')))
      {
        auto const fields = line.trimmed ().split (whitespace, Qt::SkipEmptyParts);
        if (fields.isEmpty ()) continue;
        auto const call = fields.value (0).toUpper ();
        auto const subdivision = fields.value (1).toUpper ().split (QLatin1Char (':'));
        SubdivisionKey const key {subdivision.value (0).toInt (), subdivision.value (1)};
        auto const expiry = parse_utc (fields.value (2));
        if (fields.size () != 3 || !Radio::is_callsign (call) || subdivision.size () != 2 || !key.valid () || !expiry.isValid ())
          {
            error->setText (tr ("Check this entry: %1. Use a full callsign, a qualified subdivision such as 291:MA, and an expiry in YYYY-MM-DDThh:mm:ssZ format.").arg (line));
            return;
          }
        draft << SubdivisionMapping {call, key, expiry};
      }
    if (draft.size () > 4096)
      {
        error->setText (tr ("A profile can contain up to 4096 station subdivisions."));
        return;
      }
    builtins_.subdivisions = std::move (draft);
    dialog.accept ();
  });
  if (dialog.exec () == QDialog::Accepted) update_preview ();
}

void DecodeRulesEditorWidget::build_builtin (BuiltinItem const& entry)
{
  auto * panel = new QWidget {builtin_detail_};
  auto * layout = new QVBoxLayout {panel};
  layout->setContentsMargins (0, 0, 0, 0);
  auto * title = new QLabel {entry.title, panel};
  title->setTextFormat (Qt::PlainText);
  auto font = title->font ();
  font.setBold (true);
  title->setFont (font);
  layout->addWidget (title);

  auto * when = new QGroupBox {tr ("When"), panel};
  auto * when_layout = new QVBoxLayout {when};
  auto * description = new QLabel {entry.description, when};
  description->setTextFormat (Qt::PlainText);
  description->setWordWrap (true);
  when_layout->addWidget (description);
  auto const key = entry.value_key;
  if (entry.input == BuiltinItem::Keywords)
    {
      auto original = builtins_.entries (key);
      original.removeAll (QString {});
      auto * list_editor = new RuleListEditor {
        tr ("&Entries (commas, tabs or line breaks)"),
        original, PasteListEdit::SplitMode::Keywords, when, true, 90, 145};
      list_editor->edit ()->setObjectName (QStringLiteral ("decode_rule_entries_") + key);
      list_editor->edit ()->setAccessibleName (tr ("%1 entries, separated by commas, tabs, or line breaks").arg (entry.title));
      list_editor->edit ()->setPlaceholderText (tr ("e.g. W1AW, K1ABC, POTA"));
      list_editor->on_changed = [this, key] (QStringList const& entries) {
        builtins_.options.insert (key, entries);
        update_builtin ();
      };
      when_layout->addWidget (list_editor);

      auto * scope_group = new QGroupBox {tr ("Matching && Scope"), panel};
      auto * scope_layout = new QVBoxLayout {scope_group};
      auto * shared = new QLabel {tr ("Shared by Blacklist, Whitelist and Always Pass."), scope_group};
      shared->setWordWrap (true);
      scope_layout->addWidget (shared);
      auto * match_row = new QHBoxLayout;
      auto * match_label = new QLabel {tr ("&Match in"), scope_group};
      auto * match_combo = new QComboBox {scope_group};
      compact_combo (match_combo);
      match_combo->setObjectName (QStringLiteral ("decode_rule_builtin_FiltersForWord2"));
      match_combo->setAccessibleName (tr ("Keyword filter match target"));
      match_combo->addItem (tr ("Anywhere in message"), false);
      match_combo->addItem (tr ("Sending callsign starts with"), true);
      match_combo->setCurrentIndex (builtins_.enabled (QStringLiteral ("FiltersForWord2")) ? 1 : 0);
      match_label->setBuddy (match_combo);
      match_row->addWidget (match_label);
      match_row->addWidget (match_combo, 1);
      scope_layout->addLayout (match_row);

      auto * selection_only = new QCheckBox {tr ("Filter automatic selection only"), scope_group};
      selection_only->setObjectName (QStringLiteral ("decode_rule_builtin_FiltersForWaitAndPounceOnly"));
      selection_only->setChecked (builtins_.enabled (QStringLiteral ("FiltersForWaitAndPounceOnly")));
      scope_layout->addWidget (selection_only);

      auto * scope_note = new QLabel {scope_group};
      scope_note->setWordWrap (true);
      auto update_scope_note = [scope_note] (bool only_auto) {
        scope_note->setText (only_auto
          ? tr ("These filters apply to automatic station selection (Wait & Pounce, Best S+P, CQ: First). They leave Band Activity unchanged.")
          : tr ("Applies to Band Activity and automatic station selection (Wait & Pounce, Best S+P, CQ: First). Use BP in the main window to bypass."));
      };
      update_scope_note (selection_only->isChecked ());
      scope_layout->addWidget (scope_note);

      connect (match_combo, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, match_combo] {
        builtins_.options.insert (QStringLiteral ("FiltersForWord2"), match_combo->currentData ().toBool ());
        update_builtin ();
      });
      connect (selection_only, &QCheckBox::toggled, this, [this, update_scope_note] (bool checked) {
        builtins_.options.insert (QStringLiteral ("FiltersForWaitAndPounceOnly"), checked);
        update_scope_note (checked);
        update_builtin ();
      });
      layout->addWidget (when);
      layout->addWidget (scope_group);
    }
  else if (entry.input == BuiltinItem::WantedList)
    {
      auto const initial_raw = builtins_.text (key);
      auto const draft = invalid_wanted_drafts_.constFind (key);
      auto const parsed = draft == invalid_wanted_drafts_.cend ()
        ? parse_wanted_list (initial_raw)
        : ParsedWantedList {true, draft->calls, draft->prefixes, draft->exclusions};
      auto * summary = new QLabel {when};
      summary->setObjectName (QStringLiteral ("decode_rule_parsed_") + key);
      summary->setWordWrap (true);
      summary->setTextFormat (Qt::PlainText);

      if (parsed.structured)
        {
          auto * calls_editor = new RuleListEditor {
            tr ("&Callsigns, 4-char grids, and directional CQs"),
            parsed.calls_and_directions, PasteListEdit::SplitMode::Tokens, when, true, 54, 96};
          calls_editor->edit ()->setObjectName (QStringLiteral ("decode_rule_wanted_calls_") + key);
          calls_editor->edit ()->setAccessibleName (tr ("%1 callsigns, grids, and directional CQs").arg (entry.title));
          calls_editor->edit ()->setPlaceholderText (tr ("e.g. W1AW, K8WNT, FN42, POTA"));

          auto * prefixes_editor = new RuleListEditor {
            tr ("&Prefixes (add * after 1 letter for compound prefixes, e.g. K*)"),
            parsed.prefixes, PasteListEdit::SplitMode::Tokens, when, true, 42, 74};
          prefixes_editor->edit ()->setObjectName (QStringLiteral ("decode_rule_wanted_prefixes_") + key);
          prefixes_editor->edit ()->setAccessibleName (tr ("%1 callsign prefixes").arg (entry.title));
          prefixes_editor->edit ()->setPlaceholderText (tr ("e.g. K*, DL, JA, VP8"));

          auto * exclusions_editor = new RuleListEditor {
            tr ("E&xcluded prefixes (2–3 characters excluded from prefix matches)"),
            parsed.exclusions, PasteListEdit::SplitMode::Tokens, when, true, 42, 74};
          exclusions_editor->edit ()->setObjectName (QStringLiteral ("decode_rule_wanted_exclusions_") + key);
          exclusions_editor->edit ()->setAccessibleName (tr ("%1 excluded prefixes").arg (entry.title));
          exclusions_editor->edit ()->setPlaceholderText (tr ("e.g. KH6, KL, KP"));

          when_layout->addWidget (calls_editor);
          when_layout->addWidget (prefixes_editor);
          when_layout->addWidget (exclusions_editor);
          when_layout->addWidget (summary);

          auto sync_structured = [this, key, title = entry.title, calls_editor, prefixes_editor, exclusions_editor, summary] {
            ParsedWantedList current;
            current.calls_and_directions = calls_editor->entries ();
            current.prefixes = prefixes_editor->entries ();
            current.exclusions = exclusions_editor->entries ();
            auto const error = wanted_list_error (current);
            if (error.isEmpty ())
              {
                invalid_wanted_drafts_.remove (key);
                auto const serialized = serialize_wanted_list (current);
                builtins_.options.insert (key, serialized);
                summary->setText (format_wanted_summary (serialized));
              }
            else
              {
                invalid_wanted_drafts_.insert (key, {current.calls_and_directions, current.prefixes, current.exclusions,
                                                    tr ("%1: %2").arg (title, error)});
                summary->clear ();
              }
            update_builtin ();
          };
          if (draft == invalid_wanted_drafts_.cend ()) summary->setText (format_wanted_summary (initial_raw));
          calls_editor->on_changed = [sync_structured] (QStringList const&) { sync_structured (); };
          prefixes_editor->on_changed = [sync_structured] (QStringList const&) { sync_structured (); };
          exclusions_editor->on_changed = [sync_structured] (QStringList const&) { sync_structured (); };
        }
      else
        {
          auto * notice = new QLabel {tr ("Edit this legacy pattern directly. Conversion is available when all entries fit the structured fields. Separate callsigns and directional CQs with commas, end prefixes with a semicolon (K*;), and enclose exclusions in exclamation marks (!KH6!)."), when};
          notice->setWordWrap (true);
          auto * edit = new QPlainTextEdit {initial_raw, when};
          edit->setObjectName (QStringLiteral ("decode_rule_text_") + key);
          edit->setAccessibleName (tr ("%1 raw pattern").arg (entry.title));
          edit->setTabChangesFocus (true);
          edit->setMaximumHeight (80);
          auto * convert = new QPushButton {tr ("Convert to structured fields"), when};
          convert->setObjectName (QStringLiteral ("decode_rule_convert_") + key);
          when_layout->addWidget (notice);
          when_layout->addWidget (edit);
          when_layout->addWidget (summary);
          when_layout->addWidget (convert, 0, Qt::AlignLeft);
          summary->setText (format_wanted_summary (initial_raw));
          convert->setEnabled (false);
          connect (edit, &QPlainTextEdit::textChanged, this, [this, key, edit, summary, convert] {
            auto const raw = edit->toPlainText ().toUpper ();
            builtins_.options.insert (key, raw);
            summary->setText (format_wanted_summary (raw));
            convert->setEnabled (parse_wanted_list (raw).structured);
            update_builtin ();
          });
          connect (convert, &QPushButton::clicked, this, &DecodeRulesEditorWidget::load_rule);
        }
      layout->addWidget (when);
    }
  else
    {
      if (entry.input == BuiltinItem::Territory)
        {
          auto * label = new QLabel {tr ("&Country name text"), when};
          auto * edit = new QLineEdit {builtins_.text (key), when};
          label->setBuddy (edit);
          edit->setObjectName (QStringLiteral ("decode_rule_text_") + key);
          edit->setAccessibleName (tr ("%1 country name text").arg (entry.title));
          when_layout->addWidget (label);
          when_layout->addWidget (edit);
          connect (edit, &QLineEdit::textEdited, this, [this, key] (QString const& text) {
            builtins_.options.insert (key, text);
            update_builtin ();
          });
        }
      layout->addWidget (when);
    }

  auto * then = new QGroupBox {tr ("Then"), panel};
  auto * then_layout = new QVBoxLayout {then};
  if (entry.color >= 0)
    {
      auto const index = entry.color;
      auto * enabled = new QCheckBox {tr ("Highlight"), then};
      enabled->setObjectName (QStringLiteral ("decode_rule_builtin_highlight"));
      enabled->setChecked (builtins_.colors.at (index).enabled_);
      then_layout->addWidget (enabled);
      connect (enabled, &QCheckBox::toggled, this, [this, index, id = entry.id] (bool checked) {
        remembered_builtins_.remove (id);
        builtins_.colors[index].enabled_ = checked;
        update_builtin ();
      });
      auto const& info = builtins_.colors.at (index);
      auto const bg = info.background_.style () != Qt::NoBrush ? info.background_.color () : QColor {};
      auto const fg = info.foreground_.style () != Qt::NoBrush ? info.foreground_.color () : QColor {};
      auto * colors = new HighlightColorEditor {
        decode_font_, bg, fg, false,
        [type = info.type_] (QColor const& next_bg, QColor const& next_fg) {
          DecodeHighlightingModel::HighlightInfo preview {
            type, true,
            next_fg.isValid () ? QBrush {next_fg} : QBrush {},
            next_bg.isValid () ? QBrush {next_bg} : QBrush {},
          };
          return DecodeHighlightingModel::presentation (preview);
        },
        QStringLiteral ("decode_rule_builtin_background"),
        QStringLiteral ("decode_rule_builtin_foreground"),
        QStringLiteral ("decode_rule_builtin_background_clear"),
        QStringLiteral ("decode_rule_builtin_foreground_clear"),
        then};
      colors->on_background_changed = [this, index] (QColor const& color) {
        builtins_.colors[index].background_ = color.isValid () ? QBrush {color} : QBrush {};
        update_builtin ();
      };
      colors->on_foreground_changed = [this, index] (QColor const& color) {
        builtins_.colors[index].foreground_ = color.isValid () ? QBrush {color} : QBrush {};
        update_builtin ();
      };
      then_layout->addWidget (colors);
      auto * color_note = new QLabel {theme_color_note (true), then};
      color_note->setObjectName (QStringLiteral ("decode_highlighting_theme_note"));
      color_note->setWordWrap (true);
      color_note->setVisible (!color_note->text ().isEmpty ());
      then_layout->addWidget (color_note);
      auto * reset = new QPushButton {tr ("Reset this highlight to Default 1"), then};
      reset->setEnabled (!Theme::nightRendering ());
      then_layout->addWidget (reset, 0, Qt::AlignLeft);
      connect (reset, &QPushButton::clicked, this, [this, index] {
        auto const type = builtins_.colors.at (index).type_;
        auto const& defaults = DecodeHighlightingModel::default_items ();
        auto const found = std::find_if (defaults.cbegin (), defaults.cend (), [type] (DecodeHighlightingModel::HighlightInfo const& color) {
          return color.type_ == type;
        });
        if (found == defaults.cend ()) return;
        builtins_.colors[index] = *found;
        update_builtin ();
        load_rule ();
        list_->setFocus ();
      });
    }
  for (auto const& toggle : entry.toggles)
    {
      auto * button = new QCheckBox {toggle.label, then};
      button->setObjectName (QStringLiteral ("decode_rule_builtin_") + toggle.key);
      button->setChecked (builtins_.enabled (toggle.key));
      then_layout->addWidget (button);
      connect (button, &QCheckBox::toggled, this, [this, key = toggle.key, id = entry.id, modifier = toggle.modifier] (bool checked) {
        if (!modifier) remembered_builtins_.remove (id);
        builtins_.options.insert (key, checked);
        update_builtin ();
      });
    }
  layout->addWidget (then);
  builtin_detail_->layout ()->addWidget (panel);
  disable_auto_default (panel);
}

void DecodeRulesEditorWidget::setup_color_presets (QMenu * menu)
{
  using Model = DecodeHighlightingModel;
  QList<QPair<QAction *, Model::ColorPreset const *>> presets;
  auto refresh = [this] {
    auto const * selected = list_->currentItem ();
    rebuild_list (selected ? selected->data (Qt::UserRole + 2).toString () : QString {});
  };
  auto add = [this, menu, &presets, refresh] (QString const& label, Model::ColorPreset const& preset) {
    auto * action = menu->addAction (label);
    action->setCheckable (true);
    presets.append ({action, &preset});
    connect (action, &QAction::triggered, this, [this, colors = &preset, refresh] {
      Model model;
      model.items (builtins_.colors);
      if (!model.apply_color_preset (*colors))
        {
          MessageBox::warning_message (this, tr ("Color Preset Error"), tr ("Reset decode highlighting to a default configuration and try again."));
          return;
        }
      builtins_.colors = model.items ();
      refresh ();
    });
  };
  add (tr ("Default 1 colors (original)"), Model::default_color_preset ());
  add (tr ("Default 2 colors (alternative)"), Model::default2_color_preset ());
  menu->addSeparator ();
  add (tr ("Red/green color-vision friendly"), Model::red_green_color_vision_preset ());
  add (tr ("Blue/yellow color-vision friendly"), Model::blue_yellow_color_vision_preset ());
  add (tr ("High contrast"), Model::high_contrast_color_preset ());
  menu->addSeparator ();
  add (tr ("Dark shack"), Model::dark_shack_color_preset ());
  add (tr ("Solarized"), Model::solarized_color_preset ());
  add (tr ("Monochrome"), Model::monochrome_color_preset ());
  connect (menu, &QMenu::aboutToShow, this, [this, presets] {
    Model model;
    model.items (builtins_.colors);
    QList<QAction *> matches;
    for (auto const& preset : presets)
      if (model.matches_color_preset (*preset.second)) matches << preset.first;
    for (auto const& preset : presets) preset.first->setChecked (matches.size () == 1 && matches.first () == preset.first);
  });
  menu->addSeparator ();
  auto * reset = menu->addMenu (tr ("Reset built-in colors, priorities, and enabled states"));
  auto add_reset = [this, reset, refresh] (QString const& label, Model::HighlightItems const& colors) {
    auto * action = reset->addAction (label);
    connect (action, &QAction::triggered, this, [this, label, items = &colors, refresh] {
      if (MessageBox::query_message (this, tr ("Reset Built-in Highlighting"),
                                     tr ("Reset all built-in highlight colors, enabled states, and priorities to %1? Custom rules and filter settings are kept.").arg (label)) != MessageBox::Yes) return;
      builtins_.colors = *items;
      refresh ();
    });
  };
  add_reset (tr ("Default 1"), Model::default_items ());
  add_reset (tr ("Default 2"), Model::default_items2 ());
}

void DecodeRulesEditorWidget::update_rule_actions ()
{
  if (!matches_view (rule (), current_view ()))
    {
      set_current_view (AllRules, false);
      rebuild_list (rule ().definition_.id_);
      return;
    }
  build_actions ();
  update_rule ();
}

void DecodeRulesEditorWidget::build_conditions ()
{
  clear_rows (conditions_);
  for (int index = 0; index < rule ().definition_.expression_.children_.size (); ++index)
    conditions_->layout ()->addWidget (condition_editor ({index}, conditions_));
  disable_auto_default (conditions_);
}

void DecodeRulesEditorWidget::add_expression (Path const& parent, Kind kind)
{
  auto& children = expression (parent).children_;
  auto child = parent;
  child << children.size ();
  children << new_expression (kind);
  build_conditions ();
  if (kind == Kind::Not) child << 0;
  auto const prefix = kind == Kind::Any || kind == Kind::All ? QStringLiteral ("decode_rule_group_") : QStringLiteral ("decode_rule_condition_");
  if (auto * editor = conditions_->findChild<QComboBox *> (prefix + path_name (child))) editor->setFocus ();
  update_preview ();
}

void DecodeRulesEditorWidget::remove_expression (Path path)
{
  auto const index = path.takeLast ();
  auto& children = expression (path).children_;
  if (children.size () <= 1) return;
  children.removeAt (index);
  build_conditions ();
  logic_->setFocus ();
  update_preview ();
}

QWidget * DecodeRulesEditorWidget::condition_editor (Path const& path, QWidget * parent)
{
  auto parent_path = path;
  parent_path.removeLast ();
  auto const position = path_name (path);
  auto const& node = expression (path);
  auto * row = new QWidget {parent};
  auto * rows = new QVBoxLayout {row};
  rows->setContentsMargins (0, 0, 0, 0);
  auto * line = new QHBoxLayout;
  auto * remove = new QPushButton {QStringLiteral ("−"), row};
  remove->setFixedWidth (remove->sizeHint ().height ());
  remove->setAccessibleName (tr ("Remove condition %1").arg (position));
  remove->setEnabled (expression (parent_path).children_.size () > 1);
  connect (remove, &QPushButton::clicked, this, [this, path] { remove_expression (path); });
  rows->addLayout (line);

  if (node.kind_ != Kind::Predicate)
    {
      if (node.kind_ == Kind::Not) line->addWidget (new QLabel {tr ("This condition does not match"), row}, 1);
      else
        {
          auto * logic = new QComboBox {row};
          logic->setObjectName (QStringLiteral ("decode_rule_group_") + position);
          logic->setAccessibleName (tr ("Condition group %1 logic").arg (position));
          add_logic_choices (logic);
          logic->setCurrentIndex (logic->findData (static_cast<int> (node.kind_)));
          line->addWidget (logic, 1);
          connect (logic, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, logic] {
            expression (path).kind_ = static_cast<Kind> (logic->currentData ().toInt ());
            update_preview ();
          });
        }
      line->addWidget (remove);
      auto * content = new QWidget {row};
      auto * nested = new QVBoxLayout {content};
      nested->setContentsMargins (12, 0, 0, 0);
      for (int index = 0; index < node.children_.size (); ++index)
        {
          auto child = path;
          child << index;
          nested->addWidget (condition_editor (child, content));
        }
      if (node.kind_ != Kind::Not)
        {
          auto * buttons = new WrappingRow;
          auto * add = new QPushButton {tr ("Add Condition"), content};
          add->setAccessibleName (tr ("Add condition to group %1").arg (position));
          buttons->addWidget (add);
          connect (add, &QPushButton::clicked, this, [this, path] { add_expression (path, Kind::Predicate); });
          if (path.size () < 4)
            {
              auto * group = new QPushButton {tr ("Add Group"), content};
              group->setAccessibleName (tr ("Add subgroup to group %1").arg (position));
              buttons->addWidget (group);
              connect (group, &QPushButton::clicked, this, [this, path] { add_expression (path, Kind::Any); });
              auto * exception = new QPushButton {tr ("Add Negation"), content};
              exception->setAccessibleName (tr ("Add negation to group %1").arg (position));
              buttons->addWidget (exception);
              connect (exception, &QPushButton::clicked, this, [this, path] { add_expression (path, Kind::Not); });
            }
          nested->addLayout (buttons);
        }
      rows->addWidget (content);
      return row;
    }

  auto const& condition = node.condition_;
  auto * field = new QComboBox {row};
  auto const field_id = QStringLiteral ("decode_rule_condition_") + position;
  field->setObjectName (field_id);
  field->setAccessibleName (tr ("Condition %1 field").arg (position));
  compact_combo (field, 6);
  std::optional<PredicateGroup> previous_group;
  for (auto const& option : predicate_types)
    {
      if (previous_group && *previous_group != option.group)
        field->insertSeparator (field->count ());
      previous_group = option.group;
      field->addItem (tr (option.label), static_cast<int> (option.type));
    }
  field->setCurrentIndex (field->findData (static_cast<int> (predicate_for (condition))));
  field->setToolTip (field->currentText ());
  line->addWidget (field, 3);
  connect (field, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, field, field_id] {
    if (!field->currentData ().isValid ()) return;
    expression (path).condition_ = new_condition (static_cast<Predicate> (field->currentData ().toInt ()));
    build_conditions ();
    if (auto * editor = conditions_->findChild<QComboBox *> (field_id)) editor->setFocus ();
    update_preview ();
  });

  auto const value_id = QStringLiteral ("decode_rule_value_") + position;
  auto const value_name = tr ("Condition %1 value").arg (position);
  if (yes_no_field (condition.field_))
    {
      auto * yes_no = new QComboBox {row};
      yes_no->setObjectName (value_id);
      yes_no->setAccessibleName (value_name);
      yes_no->addItem (tr ("Yes"), QStringLiteral ("true"));
      yes_no->addItem (tr ("No"), QStringLiteral ("false"));
      yes_no->setCurrentIndex (yes_no->findData (condition.values_.value (0)));
      line->addWidget (yes_no, 2);
      connect (yes_no, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, yes_no] {
        expression (path).condition_.values_ = QStringList {yes_no->currentData ().toString ()};
        update_preview ();
      });
    }
  else if (condition.field_ == Field::History)
    {
      auto const& history = condition.history_;
      auto * status = new QComboBox {row};
      status->setObjectName (value_id);
      status->setAccessibleName (tr ("Condition %1 history status").arg (position));
      compact_combo (status, 10);
      status->addItem (tr ("Not worked"), static_cast<int> (HistoryStatus::NotWorked));
      status->addItem (tr ("Worked"), static_cast<int> (HistoryStatus::Worked));
      status->addItem (tr ("Confirmed via LoTW"), static_cast<int> (HistoryStatus::ConfirmedLoTW));
      status->addItem (tr ("Not confirmed via LoTW"), static_cast<int> (HistoryStatus::NotConfirmedLoTW));
      status->addItem (tr ("Worked but unconfirmed (LoTW)"), static_cast<int> (HistoryStatus::WorkedUnconfirmedLoTW));
      auto const current_status = history_status_for (condition);
      if (current_status == HistoryStatus::NotWorkedUnconfirmedLoTW)
        status->addItem (tr ("Not worked or already confirmed (LoTW)"), static_cast<int> (HistoryStatus::NotWorkedUnconfirmedLoTW));
      status->setCurrentIndex (status->findData (static_cast<int> (current_status)));
      status->setToolTip (status->currentText ());
      connect (status, &QComboBox::currentTextChanged, status, &QWidget::setToolTip);
      rows->addWidget (status);
      auto * explanation = new QLabel {row};
      explanation->setObjectName (value_id + QStringLiteral ("_explanation"));
      explanation->setWordWrap (true);
      rows->addWidget (explanation);
      auto explain = [explanation, status] (HistoryStatus choice) {
        QString text;
        if (choice == HistoryStatus::NotConfirmedLoTW)
          text = tr ("Requires complete LoTW data with no confirmation, even if there are no contacts in scope.");
        else if (choice == HistoryStatus::WorkedUnconfirmedLoTW)
          text = tr ("Requires a contact in scope and complete LoTW data showing none confirmed.");
        explanation->setText (text);
        explanation->setVisible (!text.isEmpty ());
        status->setAccessibleDescription (text);
      };
      explain (current_status);
      connect (status, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, status, explain] {
        auto const choice = static_cast<HistoryStatus> (status->currentData ().toInt ());
        apply_history_status (expression (path).condition_, choice);
        explain (choice);
        update_preview ();
      });
      auto * scope = new WrappingRow;
      auto * band = new QComboBox {row};
      band->setAccessibleName (tr ("Condition %1 history band").arg (position));
      band->addItem (tr ("Any band"));
      band->addItem (tr ("Receive band"));
      band->addItems (band_names ());
      auto const& band_selector = history.band_selector_;
      int band_index = band_selector.kind_ == Scope::CurrentReception ? 1 : 0;
      if (band_selector.kind_ == Scope::Specific)
        {
          band_index = band->findText (band_selector.value_);
          if (band_index < 0)
            {
              band_index = band->count ();
              band->addItem (band_selector.value_);
            }
        }
      band->setCurrentIndex (band_index);
      scope->addWidget (band);
      auto * mode = new QCheckBox {tr ("Receive mode"), row};
      mode->setAccessibleName (tr ("Condition %1 history on receive mode only").arg (position));
      mode->setChecked (history.mode_selector_.kind_ == Scope::CurrentReception);
      scope->addWidget (mode);
      auto * today = new QCheckBox {tr ("Today (UTC)"), row};
      today->setAccessibleName (tr ("Condition %1 history today in UTC only").arg (position));
      today->setChecked (history.time_.kind_ == TimeSelector::Kind::TodayUTC);
      scope->addWidget (today);
      rows->addLayout (scope);
      connect (band, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, band] (int choice) {
        auto& selector = expression (path).condition_.history_.band_selector_;
        selector = {choice == 0 ? Scope::Any : choice == 1 ? Scope::CurrentReception : Scope::Specific,
                    choice > 1 ? band->currentText () : QString {}};
        update_preview ();
      });
      connect (mode, &QCheckBox::toggled, this, [this, path] (bool checked) {
        expression (path).condition_.history_.mode_selector_.kind_ = checked ? Scope::CurrentReception : Scope::Any;
        update_preview ();
      });
      connect (today, &QCheckBox::toggled, this, [this, path] (bool checked) {
        expression (path).condition_.history_.time_.kind_ = checked ? TimeSelector::Kind::TodayUTC : TimeSelector::Kind::AllTime;
        update_preview ();
      });
      if (history.dimension_ == Dimension::Grid)
        {
          auto * precision = new QComboBox {row};
          precision->setAccessibleName (tr ("Condition %1 history grid precision").arg (position));
          for (auto digits : {2, 4, 6, 8}) precision->addItem (tr ("%1-character grid").arg (digits), digits);
          precision->setCurrentIndex (precision->findData (history.grid_precision_));
          rows->addWidget (precision, 0, Qt::AlignLeft);
          connect (precision, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, precision] {
            expression (path).condition_.history_.grid_precision_ = precision->currentData ().toInt ();
            update_preview ();
          });
        }
    }
  else if (condition.operator_ == Operator::Range)
    {
      auto add_bound = [&] (bool minimum, QString const& id, QString const& label) {
        auto const value = minimum ? condition.minimum_ : condition.maximum_;
        auto * bound = new QDoubleSpinBox {row};
        bound->setObjectName (id);
        bound->setAccessibleName (label);
        double lower {0.}, upper {120.};
        switch (condition.field_)
          {
          case Field::SNR: lower = -120.; bound->setSuffix (tr (" dB")); break;
          case Field::AudioFrequency: upper = 100000.; bound->setDecimals (0); bound->setSuffix (tr (" Hz")); break;
          case Field::AbsoluteDT: bound->setDecimals (3); bound->setSuffix (tr (" s")); break;
          case Field::Distance: upper = 20100.; bound->setSuffix (tr (" km")); break;
          case Field::Bearing: upper = 360.; bound->setSuffix (tr ("°")); break;
          case Field::LoTWUploadAge: upper = 36500.; bound->setDecimals (0); bound->setSuffix (tr (" days")); break;
          default: break;
          }
        bound->setRange (std::min (lower, value), std::max (upper, value));
        bound->setValue (value);
        line->addWidget (bound, 1);
        connect (bound, qOverload<double> (&QDoubleSpinBox::valueChanged), this, [this, path, minimum] (double limit) {
          auto& condition = expression (path).condition_;
          (minimum ? condition.minimum_ : condition.maximum_) = limit;
          update_preview ();
        });
      };
      auto const both = condition.has_minimum_ && condition.has_maximum_;
      if (condition.has_minimum_) add_bound (true, value_id, both ? tr ("Condition %1 minimum").arg (position) : value_name);
      if (both)
        {
          auto * to_label = new QLabel {tr ("to"), row};
          to_label->setObjectName (value_id + QStringLiteral ("_to"));
          line->addWidget (to_label);
        }
      if (condition.has_maximum_) add_bound (false, both ? value_id + QStringLiteral ("_maximum") : value_id,
                                            both ? tr ("Condition %1 maximum").arg (position) : value_name);
      if (condition.field_ == Field::Distance || condition.field_ == Field::Bearing)
        {
          auto * fallback = new QSpinBox {row};
          auto * label = new QLabel {tr ("&Recent grid fallback"), row};
          label->setBuddy (fallback);
          fallback->setAccessibleName (tr ("Condition %1 maximum recent grid age in seconds").arg (position));
          fallback->setRange (0, 600);
          fallback->setSpecialValueText (tr ("Off"));
          fallback->setSuffix (tr (" s"));
          fallback->setValue (std::max (0, condition.maximum_age_seconds_));
          auto * fallback_row = new WrappingRow;
          fallback_row->addWidget (label);
          fallback_row->addWidget (fallback);
          rows->addLayout (fallback_row);
          connect (fallback, qOverload<int> (&QSpinBox::valueChanged), this, [this, path] (int seconds) {
            expression (path).condition_.maximum_age_seconds_ = seconds ? seconds : -1;
            update_preview ();
          });
        }
    }
  else if (condition.field_ == Field::Watchlist)
    {
      auto * watchlist = new QComboBox {row};
      watchlist->setObjectName (value_id);
      watchlist->setAccessibleName (value_name);
      compact_combo (watchlist, 16);
      watchlist->addItem (tr ("Choose a watchlist"));
      for (auto const& item : builtins_.watchlists)
        watchlist->addItem (item.name_, item.id_);
      auto const current = condition.values_.value (0);
      auto index = watchlist->findData (current);
      if (!current.isEmpty () && index < 0)
        {
          index = watchlist->count ();
          watchlist->addItem (tr ("Missing watchlist"), current);
        }
      watchlist->setCurrentIndex (std::max (0, index));
      line->addWidget (watchlist, 2);
      connect (watchlist, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, watchlist] {
        auto const id = watchlist->currentData ().toString ();
        expression (path).condition_.values_ = id.isEmpty () ? QStringList {} : QStringList {id};
        update_preview ();
      });
    }
  else if (condition.field_ == Field::ReportedGrid && (condition.operator_ == Operator::IsPresent || condition.operator_ == Operator::IsMissing))
    {
      auto * reported = new QComboBox {row};
      reported->setObjectName (value_id);
      reported->setAccessibleName (value_name);
      reported->addItem (tr ("Yes"), static_cast<int> (Operator::IsPresent));
      reported->addItem (tr ("No"), static_cast<int> (Operator::IsMissing));
      reported->setCurrentIndex (reported->findData (static_cast<int> (condition.operator_)));
      line->addWidget (reported, 2);
      connect (reported, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, path, reported] {
        expression (path).condition_.operator_ = static_cast<Operator> (reported->currentData ().toInt ());
        update_preview ();
      });
    }
  else if ((condition.field_ == Field::FullCallsign && condition.operator_ != Operator::Regex) || condition.field_ == Field::DXCCPrefix
           || (condition.field_ == Field::ReportedGrid && condition.operator_ == Operator::GridWithin))
    {
      auto * list_editor = new RuleListEditor {
        {}, condition.values_, PasteListEdit::SplitMode::Tokens, row, true, 46, 84};
      list_editor->edit ()->setObjectName (value_id);
      list_editor->edit ()->setAccessibleName (value_name);
      list_editor->edit ()->setPlaceholderText (
        condition.field_ == Field::ReportedGrid ? tr ("e.g. FN31, JO31 (paste separated by commas, spaces, or lines)")
        : condition.field_ == Field::DXCCPrefix ? tr ("e.g. K, DL, JA (paste separated by commas, spaces, or lines)")
        : tr ("e.g. W1AW, K1ABC (paste separated by commas, spaces, or lines)"));
      list_editor->on_changed = [this, path] (QStringList const& values) {
        expression (path).condition_.values_ = values;
        update_preview ();
      };
      line->addWidget (list_editor, 2);
    }
  else if (!yes_no_field (condition.field_) && condition.operator_ != Operator::IsPresent
           && condition.operator_ != Operator::IsMissing)
    {
      auto const values = condition.values_.join (QStringLiteral (", "));
      QLineEdit * editor {nullptr};
      if (condition.field_ == Field::Band || condition.field_ == Field::Mode || condition.field_ == Field::Continent)
        {
          auto * choices = new QComboBox {row};
          compact_combo (choices);
          choices->setEditable (true);
          choices->setInsertPolicy (QComboBox::NoInsert);
          if (condition.field_ == Field::Continent) choices->addItems ({"AF", "AN", "AS", "EU", "NA", "OC", "SA"});
          else choices->addItems (condition.field_ == Field::Band ? band_names () : mode_names ());
          choices->setCurrentIndex (-1);
          editor = choices->lineEdit ();
          choices->setAccessibleName (value_name);
          line->addWidget (choices, 2);
        }
      else
        {
          editor = new QLineEdit {row};
          editor->setMinimumWidth (60);
          line->addWidget (editor, 2);
        }
      editor->setObjectName (value_id);
      editor->setAccessibleName (value_name);
      editor->setPlaceholderText (condition.field_ == Field::DirectedCQ ? tr ("e.g. POTA, SOTA")
        : condition.field_ == Field::Subdivision ? tr ("e.g. 291:MA, 1:ON")
        : condition.operator_ == Operator::EqualsAny || condition.operator_ == Operator::StartsWith
        ? tr ("Comma-separated values") : tr ("Enter a value"));
      editor->setText (values);
      connect (editor, &QLineEdit::textChanged, this, [this, path] (QString const& text) {
        auto& condition = expression (path).condition_;
        condition.values_ = condition_values (condition.field_, condition.operator_, text);
        update_preview ();
      });
    }
  line->addWidget (remove);
  return row;
}

void DecodeRulesEditorWidget::build_actions ()
{
  clear_rows (actions_);
  auto const& actions = rule ().actions_;
  auto const groups = build_action_groups (actions);
  bool const has_highlight = std::any_of (groups.cbegin (), groups.cend (), [] (ActionGroup const& group) {
    return group.is_highlight_group;
  });
  auto const note = has_highlight ? theme_color_note (false) : QString {};
  custom_color_note_->setText (note);
  custom_color_note_->setVisible (!note.isEmpty ());
  bool const has_hide = std::any_of (actions.cbegin (), actions.cend (), [] (PolicyAction const& action) {
    return action.kind_ == Action::SuppressVisibility;
  });
  visibility_scope_->setText (has_hide
    ? tr ("Hide applies to Band Activity during normal operation. BP bypasses it. Built-in and custom alerts can still play.")
    : tr ("Visibility actions apply to Band Activity during normal operation. BP bypasses them."));
  visibility_scope_->setVisible (std::any_of (actions.cbegin (), actions.cend (), [] (PolicyAction const& action) {
    return is_visibility (action.kind_);
  }));
  int const valid_action_count = std::count_if (actions.cbegin (), actions.cend (), [] (PolicyAction const& action) {
    return !is_highlight (action.kind_) || action.color_.isValid ();
  });
  add_action_->setEnabled (valid_action_count < PolicySet::maximum_actions_per_rule - 1
                           && groups.size () < PolicySet::maximum_actions_per_rule);

  for (int group_index = 0; group_index < groups.size (); ++group_index)
    {
      auto const& group = groups.at (group_index);
      auto const number = group_index + 1;
      auto * row = new QWidget {actions_};
      auto * outer = new QVBoxLayout {row};
      outer->setContentsMargins (0, 0, 0, 0);
      outer->setSpacing (4);
      auto * header = new WrappingRow;

      auto * kind = new QComboBox {row};
      auto const kind_id = QStringLiteral ("decode_rule_action_%1").arg (number);
      kind->setObjectName (kind_id);
      kind->setAccessibleName (tr ("Action %1 type").arg (number));
      for (auto type : {Action::Background, Action::Notify, Action::MarkWanted, Action::SuppressVisibility, Action::AllowVisibility})
        kind->addItem (action_label (type), static_cast<int> (type));
      auto const current_kind = group.is_highlight_group ? Action::Background : actions.at (group.other_index).kind_;
      kind->setCurrentIndex (kind->findData (static_cast<int> (current_kind)));
      if (current_kind == Action::MarkWanted)
        kind->setToolTip (tr ("Marks matching stations as wanted in Call Roster."));
      header->addWidget (kind);

      connect (kind, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, group, kind, kind_id] {
        auto const next_kind = static_cast<Action> (kind->currentData ().toInt ());
        auto& list = rule ().actions_;
        if (group.is_highlight_group)
          {
            if (is_highlight (next_kind)) return;
            auto const keep = group.bg_index >= 0 && group.fg_index >= 0
              ? std::min (group.bg_index, group.fg_index)
              : (group.bg_index >= 0 ? group.bg_index : group.fg_index);
            auto const drop = group.bg_index >= 0 && group.fg_index >= 0
              ? std::max (group.bg_index, group.fg_index) : -1;
            list[keep] = new_action (next_kind, list.at (keep).id_);
            if (drop >= 0) list.removeAt (drop);
          }
        else
          {
            list[group.other_index] = new_action (next_kind, list.at (group.other_index).id_);
            if (is_highlight (next_kind))
              list.insert (group.other_index + 1,
                           PolicyAction {new_id (), Action::Foreground, ActionScope::Decode,
                                         list.at (group.other_index).target_, QColor {}});
          }
        update_rule_actions ();
        if (auto * editor = actions_->findChild<QComboBox *> (kind_id)) editor->setFocus ();
      });

      if (group.is_highlight_group)
        {
          auto * scope = new QComboBox {row};
          auto const scope_id = QStringLiteral ("decode_rule_highlight_scope_%1").arg (number);
          scope->setObjectName (scope_id);
          scope->setAccessibleName (tr ("Action %1 highlight scope").arg (number));
          scope->addItem (tr ("Sender callsign"), QStringLiteral ("sender"));
          scope->addItem (tr ("Whole decode row"), QStringLiteral ("row"));
          scope->setCurrentIndex (scope->findData (group.scope));
          header->addWidget (scope);
          connect (scope, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, group, scope, scope_id] {
            auto const next_scope = scope->currentData ().toString ();
            auto& list = rule ().actions_;
            if (group.bg_index >= 0) list[group.bg_index].target_ = next_scope;
            if (group.fg_index >= 0) list[group.fg_index].target_ = next_scope;
            update_rule_actions ();
            if (auto * editor = actions_->findChild<QComboBox *> (scope_id)) editor->setFocus ();
          });
        }
      else if (actions.at (group.other_index).kind_ == Action::Notify)
        {
          auto * alert = new QComboBox {row};
          alert->setObjectName (QStringLiteral ("decode_rule_alert_%1").arg (number));
          alert->setAccessibleName (tr ("Action %1 alert sound").arg (number));
          alert->addItem (tr ("Wanted"), QStringLiteral ("Wanted"));
          alert->addItem (tr ("DX Call"), QStringLiteral ("DXcall"));
          alert->setCurrentIndex (alert->findData (actions.at (group.other_index).target_));
          header->addWidget (alert);
          connect (alert, qOverload<int> (&QComboBox::currentIndexChanged), this, [this, index = group.other_index, alert] {
            rule ().actions_[index].target_ = alert->currentData ().toString ();
            update_preview ();
          });
        }

      auto * remove = new QPushButton {QStringLiteral ("−"), row};
      remove->setFixedWidth (remove->sizeHint ().height ());
      remove->setAccessibleName (tr ("Remove action %1").arg (number));
      remove->setEnabled (groups.size () > 1);
      header->addWidget (remove);
      connect (remove, &QPushButton::clicked, this, [this, group] {
        auto& list = rule ().actions_;
        if (group.is_highlight_group)
          {
            QList<int> indices;
            if (group.bg_index >= 0) indices << group.bg_index;
            if (group.fg_index >= 0) indices << group.fg_index;
            std::sort (indices.begin (), indices.end (), std::greater<int> ());
            for (int index : indices) list.removeAt (index);
          }
        else list.removeAt (group.other_index);
        update_rule_actions ();
        add_action_->setFocus ();
      });
      outer->addLayout (header);

      if (current_kind == Action::Notify)
        {
          auto const& action = actions.at (group.other_index);
          auto * cooldown = new QSpinBox {row};
          auto * cooldown_label = new QLabel {tr ("&Cooldown"), row};
          cooldown_label->setBuddy (cooldown);
          cooldown->setObjectName (QStringLiteral ("decode_rule_alert_cooldown_%1").arg (number));
          cooldown->setAccessibleName (tr ("Action %1 cooldown in seconds").arg (number));
          cooldown->setRange (0, 86400);
          cooldown->setSpecialValueText (tr ("Off"));
          cooldown->setSuffix (tr (" s"));
          cooldown->setValue (action.cooldown_seconds_);
          auto * repeat_group = new QComboBox {row};
          repeat_group->setObjectName (QStringLiteral ("decode_rule_alert_group_%1").arg (number));
          repeat_group->setAccessibleName (tr ("Action %1 cooldown grouping").arg (number));
          repeat_group->addItem (tr ("Per full sender"), static_cast<int> (AlertGroup::Sender));
          repeat_group->addItem (tr ("Per grid"), static_cast<int> (AlertGroup::Grid));
          repeat_group->addItem (tr ("Per DXCC"), static_cast<int> (AlertGroup::DXCC));
          repeat_group->setCurrentIndex (repeat_group->findData (static_cast<int> (action.cooldown_group_)));
          repeat_group->setEnabled (action.cooldown_seconds_ > 0);
          auto * cooldown_row = new WrappingRow;
          cooldown_row->addWidget (cooldown_label);
          cooldown_row->addWidget (cooldown);
          cooldown_row->addWidget (repeat_group);
          outer->addLayout (cooldown_row);
          connect (cooldown, qOverload<int> (&QSpinBox::valueChanged), this, [this, index = group.other_index, repeat_group] (int seconds) {
            rule ().actions_[index].cooldown_seconds_ = seconds;
            repeat_group->setEnabled (seconds > 0);
            if (!seconds)
              {
                QSignalBlocker const blocker {repeat_group};
                repeat_group->setCurrentIndex (0);
                rule ().actions_[index].cooldown_group_ = AlertGroup::Sender;
              }
            update_preview ();
          });
          connect (repeat_group, qOverload<int> (&QComboBox::currentIndexChanged), this,
                   [this, index = group.other_index, repeat_group] {
            rule ().actions_[index].cooldown_group_ = static_cast<AlertGroup> (repeat_group->currentData ().toInt ());
            update_preview ();
          });
        }

      if (group.is_highlight_group)
        {
          auto const bg = group.bg_index >= 0 ? actions.at (group.bg_index).color_ : QColor {};
          auto const fg = group.fg_index >= 0 ? actions.at (group.fg_index).color_ : QColor {};
          auto const bg_id = QStringLiteral ("decode_rule_color_%1").arg (number);
          auto const fg_id = QStringLiteral ("decode_rule_foreground_%1").arg (number);
          auto const bg_clear_id = QStringLiteral ("decode_rule_color_clear_%1").arg (number);
          auto const fg_clear_id = QStringLiteral ("decode_rule_foreground_clear_%1").arg (number);
          auto * color_box = new QWidget {row};
          auto * indent = new QVBoxLayout {color_box};
          indent->setContentsMargins (0, 0, 0, 0);
          auto * colors = new HighlightColorEditor {
            decode_font_, bg, fg, group.scope != QLatin1String {"row"},
            [] (QColor const& next_bg, QColor const& next_fg) {
              return Theme::TextStyle {{next_bg, next_fg}};
            },
            bg_id, fg_id, bg_clear_id, fg_clear_id, color_box};
          colors->on_background_changed = [this, group, bg_id] (QColor const& color) {
            auto& list = rule ().actions_;
            if (group.bg_index >= 0) list[group.bg_index].color_ = color;
            else if (color.isValid ())
              {
                PolicyAction action {new_id (), Action::Background, ActionScope::Decode, group.scope, color};
                list.insert (group.fg_index >= 0 ? group.fg_index : list.size (), action);
              }
            update_rule_actions ();
            if (auto * editor = actions_->findChild<QPushButton *> (bg_id)) editor->setFocus ();
          };
          colors->on_foreground_changed = [this, group, fg_id] (QColor const& color) {
            auto& list = rule ().actions_;
            if (group.fg_index >= 0) list[group.fg_index].color_ = color;
            else if (color.isValid ())
              {
                PolicyAction action {new_id (), Action::Foreground, ActionScope::Decode, group.scope, color};
                list.insert (group.bg_index >= 0 ? group.bg_index + 1 : list.size (), action);
              }
            update_rule_actions ();
            if (auto * editor = actions_->findChild<QPushButton *> (fg_id)) editor->setFocus ();
          };
          indent->addWidget (colors);
          outer->addWidget (color_box);
        }

      actions_->layout ()->addWidget (row);
    }
  disable_auto_default (actions_);
}

void DecodeRulesEditorWidget::update_preview ()
{
  auto const unnamed = std::any_of (rules_.cbegin (), rules_.cend (), [] (PolicyRule const& rule) {
    return rule.definition_.name_.trimmed ().isEmpty ();
  });
  QString empty_rule_error;
  QList<PolicyRule> effective_rules;
  QList<int> effective_rule_map;
  for (int index = 0; index < rules_.size (); ++index)
    {
      auto copy = rules_.at (index);
      QList<PolicyAction> valid_actions;
      for (auto const& action : copy.actions_)
        {
          if (is_highlight (action.kind_) && !action.color_.isValid ()) continue;
          valid_actions << action;
        }
      if (valid_actions.isEmpty ())
        {
          if (empty_rule_error.isEmpty ())
            empty_rule_error = tr ("Choose a background or foreground color for %1, or add another action.")
              .arg (rule_item_title (copy));
          continue;
        }
      copy.actions_ = std::move (valid_actions);
      effective_rules << std::move (copy);
      effective_rule_map << index;
    }

  PolicySet const preview_policy {effective_rules};
  auto const problem = !invalid_wanted_drafts_.isEmpty () ? invalid_wanted_drafts_.cbegin ()->error
    : unnamed ? tr ("Enter a name for every rule.")
    : !empty_rule_error.isEmpty () ? empty_rule_error
    : !preview_policy.valid () ? preview_policy.errors ().value (0)
    : watchlist_reference_error (rules_, builtins_);
  validation_error_ = problem;
  validation_->setText (problem);
  validation_->setVisible (!problem.isEmpty ());
  Q_EMIT validity_changed (problem.isEmpty ());

  if (!invalid_wanted_drafts_.isEmpty () || unnamed || !preview_policy.valid ())
    {
      show_hidden_colors_->setVisible (false);
      preview_->setPlainText (tr ("Complete the rule to preview its effects."));
      return;
    }
  auto const sample = sample_->currentIndex ();
  if (sample < 0 || sample >= samples_.size ()) return;
  auto const& selected_sample = samples_.at (sample);
  auto context = selected_sample.context;
  context.watchlists_ = builtins_.watchlists;
  for (auto& candidate : context.calls_)
    {
      candidate.subdivision_ = find_subdivision (builtins_.subdivisions, candidate.full_callsign_, context.evaluation_utc_);
      if (candidate.subdivision_.valid ())
        candidate.provenance_[Field::Subdivision] = {FactSource::User, QStringLiteral ("Decode Rules"), context.evaluation_utc_};
      else
        candidate.provenance_.remove (Field::Subdivision);
    }
  auto const plan = evaluate_editor_rules (preview_policy, context);
  if (!plan.valid ())
    {
      show_hidden_colors_->setVisible (false);
      preview_->setPlainText (plan.errors_.value (0));
      return;
    }

  auto const effects = editor_rule_effects (plan);
  auto const builtins = builtin_preview_ ? builtin_preview_ (builtins_, selected_sample) : BuiltinRulePreview {};
  auto const use_custom_visibility = !builtins.bypass && selected_sample.special_activity == SpecialOperatingActivity::NONE;
  auto const hidden = builtins.hides_band_activity || builtins.other_band_activity_suppression
    || (effects.hide && use_custom_visibility && !builtins.keeps_caller_visible);
  show_hidden_colors_->setVisible (hidden);
  bool const paint_colors = !hidden || show_hidden_colors_->isChecked ();

  auto const selected = selected_rule ();
  int selected_in_preview = -1;
  if (selected >= 0) selected_in_preview = effective_rule_map.indexOf (selected);

  QStringList details;
  if (!empty_rule_error.isEmpty ()) details << tr ("Rules without an action are omitted from this preview.");
  if (selected >= 0 && !rules_.at (selected).definition_.enabled_)
    details << tr ("Selected rule is disabled.");
  else if (selected_in_preview >= 0)
    {
      auto const matched = std::any_of (plan.evaluation_.matches_.cbegin (), plan.evaluation_.matches_.cend (), [selected_in_preview] (RuleMatch const& match) {
        return match.rule_index_ == selected_in_preview;
      });
      auto const unknown = std::any_of (plan.evaluation_.explanations_.cbegin (), plan.evaluation_.explanations_.cend (), [selected_in_preview] (Explanation const& explanation) {
        return explanation.rule_index_ == selected_in_preview && explanation.node_index_ == 0 && explanation.outcome_ == Truth::Unknown;
      });
      details << (matched ? tr ("Selected rule matches.") : unknown ? tr ("Selected rule cannot be evaluated with the available facts.") : tr ("Selected rule does not match."));
      if (unknown)
        {
          QStringList facts;
          for (auto const& entry : plan.evaluation_.explanations_)
            if (entry.rule_index_ == selected_in_preview && entry.kind_ == Kind::Predicate && entry.outcome_ == Truth::Unknown)
              {
                auto fact = field_name (entry.field_);
                if (!entry.provenance_.detail_.isEmpty ())
                  fact = tr ("%1 (%2)").arg (fact, entry.provenance_.detail_);
                else if (entry.has_history_)
                  {
                    if (entry.coverage_ == SourceCoverage::Unavailable) fact = tr ("%1 (history unavailable for this station or scope)").arg (fact);
                    else if (entry.coverage_ == SourceCoverage::Partial) fact = tr ("%1 (incomplete history)").arg (fact);
                  }
                facts << fact;
              }
          facts.removeDuplicates ();
          if (!facts.isEmpty ()) details << tr ("Unknown facts — %1").arg (facts.join (QStringLiteral (", ")));
        }
    }
  QStringList matched;
  for (auto const& match : plan.evaluation_.matches_)
    matched << effective_rules.at (match.rule_index_).definition_.name_;
  matched.removeDuplicates ();
  if (!matched.isEmpty ()) details << tr ("Custom rules matched — %1").arg (matched.join (QStringLiteral (", ")));
  for (auto const& entry : plan.evaluation_.explanations_)
    if (entry.kind_ == Kind::Predicate && entry.outcome_ != Truth::Unknown
        && entry.provenance_.source_ == FactSource::RecentDecode)
      {
        auto const when = utc_text (entry.provenance_.observed_at_);
        auto const where = entry.provenance_.detail_;
        details << (where.isEmpty () ? tr ("Recent grid heard at %1.").arg (when)
                                    : tr ("Recent grid heard at %1. %2").arg (when, where));
      }

  auto source = [&] (auto predicate) {
    auto const decision = std::find_if (plan.decisions_.cbegin (), plan.decisions_.cend (), predicate);
    return decision == plan.decisions_.cend () ? -1 : decision->match_.rule_index_;
  };
  auto const visibility = source ([] (ActionProposal const& decision) { return is_visibility (decision.action_.kind_); });
  auto const row_bg_rule = source ([] (ActionProposal const& decision) {
    return decision.action_.kind_ == Action::Background && decision.action_.target_ == QLatin1String {"row"};
  });
  auto const row_fg_rule = source ([] (ActionProposal const& decision) {
    return decision.action_.kind_ == Action::Foreground && decision.action_.target_ == QLatin1String {"row"};
  });
  auto const sender_bg_rule = source ([] (ActionProposal const& decision) {
    return decision.action_.kind_ == Action::Background && decision.action_.target_ == QLatin1String {"sender"};
  });
  auto const sender_fg_rule = source ([] (ActionProposal const& decision) {
    return decision.action_.kind_ == Action::Foreground && decision.action_.target_ == QLatin1String {"sender"};
  });
  auto const alert_rule = source ([&] (ActionProposal const& decision) {
    return decision.action_.kind_ == Action::Notify && decision.action_.target_ == effects.alert;
  });
  auto rule_name = [&effective_rules] (int index) -> QString const& {return effective_rules.at (index).definition_.name_;};
  if (visibility >= 0)
    {
      if (builtins.hides_band_activity && !effects.hide)
        details << tr ("Built-in filtering takes priority over Keep from %1.").arg (rule_name (visibility));
      else if (effects.hide && builtins.keeps_caller_visible)
        details << tr ("Keep callers visible overrides Hide from %1.").arg (rule_name (visibility));
      else if (!use_custom_visibility)
        details << (builtins.bypass ? tr ("BP bypasses the visibility action from %1.")
                                    : tr ("This operating activity bypasses the visibility action from %1.")).arg (rule_name (visibility));
      else details << (effects.hide ? tr ("Hidden by %1.") : tr ("Kept visible by %1.")).arg (rule_name (visibility));
    }
  if (alert_rule >= 0) details << tr ("Custom alert by %1.").arg (rule_name (alert_rule));
  if (!effects.wanted_rule_names.isEmpty ())
    details << tr ("Call Roster Wanted by %1.").arg (effects.wanted_rule_names.join (QStringLiteral (", ")));

  if (selected_in_preview >= 0)
    for (auto const& proposal : plan.proposals_)
      if (proposal.match_.rule_index_ == selected_in_preview)
        {
          auto const& action = proposal.action_;
          int winner = -1;
          if (is_visibility (action.kind_)) winner = visibility;
          else if (action.kind_ == Action::Notify) winner = alert_rule;
          else if (action.kind_ == Action::Background && action.target_ == QLatin1String {"row"}) winner = row_bg_rule;
          else if (action.kind_ == Action::Foreground && action.target_ == QLatin1String {"row"}) winner = row_fg_rule;
          else if (action.kind_ == Action::Background && action.target_ == QLatin1String {"sender"}) winner = sender_bg_rule;
          else if (action.kind_ == Action::Foreground && action.target_ == QLatin1String {"sender"}) winner = sender_fg_rule;
          if (winner >= 0 && winner != selected_in_preview)
            details << tr ("%1 takes priority for %2.").arg (rule_name (winner), action_channel_label (action));
        }

  auto const sender = std::find_if (context.calls_.cbegin (), context.calls_.cend (), [] (CallCandidate const& candidate) {
    return candidate.is_target_;
  });
  bool const custom_sender_applied = sender != context.calls_.cend ()
    && sender->call_start_ >= 0 && sender->call_length_ > 0
    && (effects.sender_background.isValid () || effects.sender_foreground.isValid ());

  bool const has_any_highlight = row_bg_rule >= 0 || row_fg_rule >= 0 || custom_sender_applied
    || builtins.row_highlight.background_source_.has_value ()
    || builtins.row_highlight.foreground_source_.has_value ()
    || !builtins.spans.isEmpty ();
  if (paint_colors)
    {
      if (hidden) details << tr ("Showing colors as the row would appear if visible.");
      if (row_bg_rule >= 0)
        details << tr ("Row background from %1.").arg (rule_name (row_bg_rule));
      else if (builtins.row_highlight.background_source_)
        details << tr ("Row background from %1.").arg (DecodeHighlightingModel::highlight_name (*builtins.row_highlight.background_source_));

      if (row_fg_rule >= 0)
        details << tr ("Row text color from %1.").arg (rule_name (row_fg_rule));
      else if (builtins.row_highlight.foreground_source_)
        details << tr ("Row text color from %1.").arg (DecodeHighlightingModel::highlight_name (*builtins.row_highlight.foreground_source_));

      // Compute visible built-in span owners after later opaque spans and custom sender overlays.
      int const msg_len = context.message_.size ();
      QVector<int> bg_owner (msg_len, -1);
      QVector<int> fg_owner (msg_len, -1);
      for (int span_idx = 0; span_idx < builtins.spans.size (); ++span_idx)
        {
          auto const& span = builtins.spans.at (span_idx);
          int const start = std::max (0, span.start);
          int const end = std::min (msg_len, span.start + span.length);
          for (int pos = start; pos < end; ++pos)
            {
              bg_owner[pos] = span_idx;
              fg_owner[pos] = span_idx;
            }
        }
      if (custom_sender_applied)
        {
          int const start = std::max (0, sender->call_start_);
          int const end = std::min (msg_len, sender->call_start_ + sender->call_length_);
          for (int pos = start; pos < end; ++pos)
            {
              if (effects.sender_background.isValid ())
                {
                  bg_owner[pos] = -2;
                  fg_owner[pos] = -2;
                }
              else if (effects.sender_foreground.isValid ())
                {
                  fg_owner[pos] = -2;
                }
            }
        }
      QStringList span_sources;
      for (int span_idx = 0; span_idx < builtins.spans.size (); ++span_idx)
        {
          auto const& span = builtins.spans.at (span_idx);
          if (span.source.isEmpty () || span_sources.contains (span.source)) continue;
          bool visible_owner = false;
          int const start = std::max (0, span.start);
          int const end = std::min (msg_len, span.start + span.length);
          for (int pos = start; pos < end; ++pos)
            if (bg_owner[pos] == span_idx || fg_owner[pos] == span_idx)
              {
                visible_owner = true;
                break;
              }
          if (visible_owner) span_sources << span.source;
        }
      if (!span_sources.isEmpty ())
        details << tr ("Callsign/token highlight from %1.").arg (span_sources.join (QStringLiteral (", ")));

      if (custom_sender_applied)
        {
          if (sender_bg_rule >= 0 && sender_bg_rule == sender_fg_rule)
            details << tr ("Sender highlight from %1.").arg (rule_name (sender_bg_rule));
          else
            {
              if (sender_bg_rule >= 0) details << tr ("Sender background from %1.").arg (rule_name (sender_bg_rule));
              if (sender_fg_rule >= 0) details << tr ("Sender text color from %1.").arg (rule_name (sender_fg_rule));
            }
        }
      if (Theme::systemContrast () && has_any_highlight)
        details << tr ("System Contrast is active; rule highlight colors are suppressed.");
    }
  details << builtins.details;
  details.removeDuplicates ();

  auto outcome = hidden ? tr ("Hidden in Band Activity") : tr ("Shown in Band Activity");
  if (builtins.filters_automatic_selection) outcome += QStringLiteral (" · ") + tr ("Filtered for automatic selection");
  if (!audio_enabled_) outcome += QStringLiteral (" · ") + tr ("Audio alerts off");
  auto immediate_alert = builtins.immediate_alert;
  if (!effects.alert.isEmpty ())
    {
      auto const sound = effects.alert == QStringLiteral ("Wanted") ? tr ("Wanted") : tr ("DX Call");
      bool const audio_eligible = audio_enabled_ && !context.playback_ && !builtins.suppresses_custom_alert;
      auto const suppression = audio_eligible && builtins.custom_alert_preview
        ? builtins.custom_alert_preview (effects, context) : QString {};
      if (!audio_enabled_) details << tr ("Custom %1 alert matched.").arg (sound);
      else if (context.playback_) details << tr ("%1 matched. Playback suppresses custom audio alerts.").arg (sound);
      else if (builtins.suppresses_custom_alert) details << tr ("%1 matched. Current station or mute settings suppress the alert.").arg (sound);
      else if (!suppression.isEmpty ()) details << suppression;
      else
        {
          if (!immediate_alert.isEmpty () && immediate_alert != sound)
            details << tr ("The custom %1 alert takes priority over %2.").arg (sound, immediate_alert);
          immediate_alert = sound;
        }
    }
  if (audio_enabled_ && !immediate_alert.isEmpty ())
    outcome += QStringLiteral (" · ") + tr ("Would play %1").arg (immediate_alert);
  if (audio_enabled_ && !builtins.queued_alerts.isEmpty ())
    outcome += QStringLiteral (" · ") + tr ("Queued alerts: %1").arg (builtins.queued_alerts.join (QStringLiteral (", ")));

  auto * document = preview_->document ();
  document->clear ();
  QTextCursor cursor {document};
  QTextCharFormat heading;
  heading.setFontWeight (QFont::Bold);
  cursor.insertText (outcome, heading);

  QString display_line = builtins.display_line;
  int payload_start = builtins.payload_start;
  int payload_end = builtins.payload_end;
  if (display_line.isEmpty ())
    {
      DecodedText const decoded {selected_sample.decoded_line};
      if (decoded.hasValidHeader () && !decoded.payload ().isEmpty ())
        {
          display_line = decoded.string ().left (decoded.string ().indexOf (QChar::Nbsp)).trimmed ();
          payload_start = decoded.payloadOffset ();
          payload_end = std::min (display_line.size (), payload_start + decoded.payload ().size ());
        }
      else
        {
          display_line = context.message_;
          payload_start = 0;
          payload_end = display_line.size ();
        }
    }

  QTextBlockFormat decode_block;
  QTextCharFormat decode_format;
  decode_format.setFont (decode_font_);
  if (paint_colors)
    {
      auto const row_style = DecodeHighlightingModel::compose_row_style (
        builtins.row_highlight, effects.row_background, effects.row_foreground);
      DecodeHighlightingModel::apply_row_format (decode_block, decode_format, row_style);
      if (decode_block.background ().style () != Qt::NoBrush)
        decode_format.setBackground (decode_block.background ());
    }
  cursor.insertBlock (decode_block, decode_format);
  auto const decode_start = cursor.position ();
  cursor.insertText (display_line, decode_format);

  QTextBlockFormat plain_block;
  for (auto const& detail : details)
    {
      cursor.insertBlock (plain_block, QTextCharFormat {});
      cursor.insertText (detail, QTextCharFormat {});
    }

  if (paint_colors)
    {
      auto const positions = DecodeHighlightingModel::message_positions_in_line (
        display_line, payload_start, payload_end, context.message_);
      auto paint_span = [&] (int start, int length, Theme::TextStyle const& style) {
        if (!DecodeHighlightingModel::select_message_span (cursor, positions, start, length, decode_start)) return;
        QTextCharFormat span_format;
        DecodeHighlightingModel::apply_span_format (span_format, style);
        cursor.mergeCharFormat (span_format);
      };
      for (auto const& span : builtins.spans) paint_span (span.start, span.length, span.style);
      if (custom_sender_applied)
        paint_span (sender->call_start_, sender->call_length_,
                    Theme::TextStyle {{effects.sender_background, effects.sender_foreground}});
    }
  preview_->setTextCursor (QTextCursor {document});
}

DecodeRulesDialog::DecodeRulesDialog (QList<PolicyRule> rules, QList<EditorSample> samples, QWidget * parent,
                                      BuiltinRuleSettings builtins,
                                      std::function<BuiltinRulePreview (BuiltinRuleSettings const&, EditorSample const&)> builtin_preview,
                                      bool audio_enabled, QFont decode_font)
  : QDialog {parent}
  , editor_ {new DecodeRulesEditorWidget {std::move (rules), std::move (samples), this, std::move (builtins),
                                          std::move (builtin_preview), audio_enabled, std::move (decode_font)}}
  , ok_ {nullptr}
{
  setObjectName (QStringLiteral ("decode_rules_dialog"));
  setWindowTitle (tr ("Filters, Colors & Alerts"));
  setSizeGripEnabled (true);
  resize (820, 620);

  auto * layout = new QVBoxLayout {this};
  layout->addWidget (editor_, 1);
  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this};
  ok_ = buttons->button (QDialogButtonBox::Ok);
  ok_->setObjectName (QStringLiteral ("decode_rule_ok"));
  buttons->button (QDialogButtonBox::Cancel)->setObjectName (QStringLiteral ("decode_rule_cancel"));
  auto * audio_status = new QLabel {audio_enabled
    ? tr ("Audio alerts on. Choose a voice or test audio in Settings → Colors & Alerts.")
    : tr ("Audio alerts off. Enable them in Settings → Colors & Alerts."), this};
  audio_status->setObjectName (QStringLiteral ("decode_rule_audio_status"));
  audio_status->setTextFormat (Qt::PlainText);
  audio_status->setWordWrap (true);
  auto * footer = new QHBoxLayout;
  footer->addWidget (audio_status, 1);
  footer->addWidget (buttons);
  layout->addLayout (footer);
  connect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect (editor_, &DecodeRulesEditorWidget::validity_changed, ok_, &QPushButton::setEnabled);
  ok_->setEnabled (editor_->is_valid ());
  ok_->setDefault (true);
  editor_->focus_initial_control ();
}

void DecodeRulesDialog::prepare_direct_apply ()
{
  editor_->select_filters_view ();
  ok_->setText (tr ("Apply Rules"));
}

void DecodeRulesDialog::accept ()
{
  if (!editor_->is_valid ()) return;
  accepted_rules_ = editor_->effective_rules ();
  QDialog::accept ();
}

#include "moc_DecodeRulesDialog.cpp"
