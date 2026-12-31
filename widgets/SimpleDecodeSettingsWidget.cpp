#include "SimpleDecodeSettingsWidget.hpp"

#include <algorithm>
#include <array>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaEnum>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "DecodeRules.hpp"
#include "qt_helpers.hpp"
#include "widgets/HiddenStationsDialog.hpp"
#include "widgets/MessageBox.hpp"
#include "widgets/Theme.hpp"

namespace
{
  using Highlight = DecodeHighlightingModel::Highlight;

  struct ContinentSpec
  {
    char const * key;
    char const * code;
    char const * name;
  };

  constexpr std::array<ContinentSpec, 7> kContinents {{
    {"HideEU", "EU", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "Europe")},
    {"HideNA", "NA", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "North America")},
    {"HideSA", "SA", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "South America")},
    {"HideAS", "AS", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "Asia")},
    {"HideAF", "AF", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "Africa")},
    {"HideOC", "OC", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "Oceania")},
    {"HideAN", "AN", QT_TRANSLATE_NOOP ("SimpleDecodeSettingsWidget", "Antarctica")},
  }};

  QStringList parse_keyword_entries (QString const& text, QStringList const& original)
  {
    QStringList result;
    static QRegularExpression const keyword_sep {QStringLiteral (R"([,\t])")};
    for (auto const& raw_line : text.split (QLatin1Char ('\n'), SkipEmptyParts))
      {
        auto line = raw_line;
        if (line.endsWith (QLatin1Char ('\r'))) line.chop (1);
        if (line.isEmpty ()) continue;
        // Preserve untouched legacy keyword entries that may contain literal spaces or commas.
        if (original.contains (line))
          {
            result << line;
            continue;
          }
        for (auto const& part : line.split (keyword_sep, SkipEmptyParts))
          {
            auto entry = part.trimmed ().toUpper ();
            if (!entry.isEmpty ()) result << entry;
          }
      }
    return result;
  }

  int count_non_empty (QStringList const& list)
  {
    int count = 0;
    for (auto const& item : list)
      if (!item.isEmpty ()) ++count;
    return count;
  }

  QString row_display_label (Highlight type)
  {
    auto name = DecodeHighlightingModel::highlight_name (type);
    if (type == Highlight::CQ)
      name += SimpleDecodeSettingsWidget::tr (" (also 73/RR73 if enabled in Logbook)");
    return name;
  }

  Highlight row_highlight (QTreeWidgetItem const& row)
  {
    return static_cast<Highlight> (row.data (0, Qt::UserRole).toInt ());
  }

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
    if (raw.trimmed ().isEmpty ()) return result;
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
        if (ch == QLatin1Char (',') || ch == QLatin1Char (';')) { ++pos; continue; }
        if (ch == QLatin1Char ('!'))
          {
            int next = raw.indexOf (QLatin1Char ('!'), pos + 1);
            if (next < 0) { result.structured = false; return result; }
            while (next >= 0)
              {
                auto const excl = raw.mid (pos + 1, next - pos - 1).trimmed ().toUpper ();
                if (!valid_wanted_exclusion (excl)) { result.structured = false; return result; }
                append_unique (result.exclusions, excl);
                pos = next + 1;
                if (pos < len && raw.at (pos) != QLatin1Char (',') && raw.at (pos) != QLatin1Char (';') && !raw.at (pos).isSpace ())
                  {
                    next = raw.indexOf (QLatin1Char ('!'), pos);
                    if (next < 0) { result.structured = false; return result; }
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
          { result.structured = false; return result; }
        if (end < len && raw.at (end) == QLatin1Char (';'))
          {
            if (!valid_wanted_prefix (token)) { result.structured = false; return result; }
            append_unique (result.prefixes, token);
            pos = end + 1;
          }
        else if (end < len && raw.at (end) == QLatin1Char (','))
          {
            if (token.contains (QLatin1Char ('*'))) { result.structured = false; return result; }
            append_unique (result.calls_and_directions, token);
            pos = end + 1;
          }
        else if (end == len)
          {
            if (token.contains (QLatin1Char ('*'))) { result.structured = false; return result; }
            append_unique (result.calls_and_directions, token);
            pos = end;
          }
        else { result.structured = false; return result; }
      }
    return result;
  }

  QString serialize_wanted_list (ParsedWantedList const& parsed)
  {
    QString out;
    QStringList seen;
    for (auto const& raw : parsed.calls_and_directions)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen.contains (entry)) continue;
        seen << entry;
        out += entry + QLatin1Char (',');
      }
    seen.clear ();
    for (auto const& raw : parsed.prefixes)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen.contains (entry)) continue;
        seen << entry;
        out += entry + QLatin1Char (';');
      }
    seen.clear ();
    for (auto const& raw : parsed.exclusions)
      {
        auto const entry = raw.trimmed ().toUpper ();
        if (entry.isEmpty () || seen.contains (entry)) continue;
        seen << entry;
      }
    if (!seen.isEmpty ())
      out += QLatin1Char ('!') + seen.join (QLatin1Char ('!')) + QLatin1Char ('!');
    return out;
  }

  QString wanted_list_error (ParsedWantedList const& list)
  {
    static QRegularExpression const reserved {QStringLiteral ("[*!;]")};
    for (auto const& call : list.calls_and_directions)
      if (call.contains (reserved))
        return SimpleDecodeSettingsWidget::tr ("Remove *, ! and ; from callsigns, grids and directed CQs. Enter prefixes separately.");
    for (auto const& prefix : list.prefixes)
      if (!valid_wanted_prefix (prefix))
        return SimpleDecodeSettingsWidget::tr ("Use 1–3 letters or digits per prefix, or a single letter or digit followed by * (e.g. K*).");
    for (auto const& exclusion : list.exclusions)
      if (!valid_wanted_exclusion (exclusion))
        return SimpleDecodeSettingsWidget::tr ("Use 2–3 letters or digits per excluded prefix, without punctuation (e.g. KH6).");
    return {};
  }

  QStringList split_tokens (QString const& text, bool allow_semicolon_separator = true)
  {
    QStringList result;
    static QRegularExpression const with_semi {QStringLiteral ("[\\s,;]+")};
    static QRegularExpression const without_semi {QStringLiteral ("[\\s,]+")};
    for (auto const& part : text.split (allow_semicolon_separator ? with_semi : without_semi, SkipEmptyParts))
      {
        auto const upper = part.trimmed ().toUpper ();
        if (!upper.isEmpty () && !result.contains (upper)) result << upper;
      }
    return result;
  }

  QString format_wanted_summary (QString const& raw)
  {
    if (raw.trimmed ().isEmpty ())
      return SimpleDecodeSettingsWidget::tr ("Empty");
    auto const parsed = parse_wanted_list (raw);
    if (!parsed.structured) return SimpleDecodeSettingsWidget::tr ("Custom pattern");
    QStringList parts;
    if (!parsed.calls_and_directions.isEmpty ())
      parts << SimpleDecodeSettingsWidget::tr ("%1 call/grid/CQ").arg (parsed.calls_and_directions.size ());
    if (!parsed.prefixes.isEmpty ())
      parts << (parsed.prefixes.size () == 1
                ? SimpleDecodeSettingsWidget::tr ("1 prefix")
                : SimpleDecodeSettingsWidget::tr ("%1 prefixes").arg (parsed.prefixes.size ()));
    if (!parsed.exclusions.isEmpty ())
      parts << SimpleDecodeSettingsWidget::tr ("%1 excl.").arg (parsed.exclusions.size ());
    return parts.isEmpty () ? SimpleDecodeSettingsWidget::tr ("Empty") : parts.join (QStringLiteral (" · "));
  }
}

SimpleDecodeSettingsWidget::SimpleDecodeSettingsWidget (DecodeRules::BuiltinRuleSettings const& builtins,
                                                        int custom_rule_count,
                                                        bool audio_enabled,
                                                        QFont const& decode_font,
                                                        std::function<QStringList ()> country_names_provider,
                                                        bool show_paused_migration_notice,
                                                        bool show_settings_pointers,
                                                        QWidget * parent,
                                                        std::function<bool (QString const&)> is_known_prefix)
  : QWidget {parent}
  , builtins_ {builtins}
  , custom_rule_count_ {custom_rule_count}
  , audio_enabled_ {audio_enabled}
  , decode_font_ {decode_font}
  , country_names_provider_ {std::move (country_names_provider)}
  , is_known_prefix_ {std::move (is_known_prefix)}
  , show_paused_migration_notice_ {show_paused_migration_notice}
{
  setObjectName (QStringLiteral ("simple_decode_settings_widget"));
  build_ui (show_settings_pointers);
  sync_ui_from_builtins ();
}

void SimpleDecodeSettingsWidget::build_ui (bool show_settings_pointers)
{
  auto * outer = new QVBoxLayout {this};
  outer->setContentsMargins (0, 0, 0, 0);
  outer->setSpacing (6);

  audio_off_banner_ = new QLabel {
    tr ("Audio alerts are off. Turn on Enable Audio Alerts above to hear checked sounds."), this};
  audio_off_banner_->setObjectName (QStringLiteral ("simple_audio_off_banner"));
  audio_off_banner_->setWordWrap (true);
  audio_off_banner_->setMargin (4);
  Theme::setState (audio_off_banner_, Theme::State::Information);
  audio_off_banner_->hide ();
  outer->addWidget (audio_off_banner_);

  auto * scroll = new QScrollArea {this};
  scroll->setObjectName (QStringLiteral ("simple_decode_settings_scroll"));
  scroll->setWidgetResizable (true);
  scroll->setFrameShape (QFrame::NoFrame);
  scroll->setFocusPolicy (Qt::NoFocus);

  auto * content = new QWidget {scroll};
  auto * body = new QVBoxLayout {content};
  body->setContentsMargins (0, 0, 4, 0);
  body->setSpacing (6);

  auto * notice_group = new QGroupBox {tr ("Colors && Alerts"), content};
  notice_group->setObjectName (QStringLiteral ("what_to_notice_group"));
  auto * notice_layout = new QVBoxLayout {notice_group};
  notice_layout->setContentsMargins (8, 6, 8, 6);
  notice_layout->setSpacing (4);

  auto * priority_hint = new QLabel {
    tr ("Drag rows or use Move Up / Move Down to set color priority (top match wins). "
        "Check Color and Sound separately."), notice_group};
  priority_hint->setWordWrap (true);
  notice_layout->addWidget (priority_hint);

  highlights_tree_ = new QTreeWidget {notice_group};
  highlights_tree_->setObjectName (QStringLiteral ("simple_highlights_tree"));
  highlights_tree_->setAccessibleName (tr ("Message highlights and audio alerts"));
  highlights_tree_->setColumnCount (3);
  highlights_tree_->setHeaderLabels ({tr ("Message type"), tr ("Color"), tr ("Sound")});
  highlights_tree_->setRootIsDecorated (false);
  highlights_tree_->setUniformRowHeights (true);
  highlights_tree_->setSelectionMode (QAbstractItemView::SingleSelection);
  highlights_tree_->setDragEnabled (true);
  highlights_tree_->setAcceptDrops (true);
  highlights_tree_->setDropIndicatorShown (true);
  highlights_tree_->setDragDropMode (QAbstractItemView::InternalMove);
  highlights_tree_->setDefaultDropAction (Qt::MoveAction);
  highlights_tree_->header ()->setStretchLastSection (false);
  highlights_tree_->header ()->setSectionResizeMode (0, QHeaderView::Stretch);
  highlights_tree_->header ()->setSectionResizeMode (1, QHeaderView::ResizeToContents);
  highlights_tree_->header ()->setSectionResizeMode (2, QHeaderView::ResizeToContents);
  highlights_tree_->setMinimumHeight (155);
  highlights_tree_->setMaximumHeight (195);
  highlights_tree_->installEventFilter (this);
  highlights_tree_->viewport ()->installEventFilter (this);
  notice_layout->addWidget (highlights_tree_);

  auto * hl_toolbar = new QHBoxLayout;
  move_up_button_ = new QPushButton {tr ("Move &Up"), notice_group};
  move_up_button_->setObjectName (QStringLiteral ("simple_move_up_button"));
  move_up_button_->setAutoDefault (false);
  move_down_button_ = new QPushButton {tr ("Move &Down"), notice_group};
  move_down_button_->setObjectName (QStringLiteral ("simple_move_down_button"));
  move_down_button_->setAutoDefault (false);
  edit_color_button_ = new QPushButton {tr ("Edit &Color…"), notice_group};
  edit_color_button_->setObjectName (QStringLiteral ("simple_edit_color_button"));
  edit_color_button_->setAutoDefault (false);

  presets_button_ = new QPushButton {tr ("Color Presets"), notice_group};
  presets_button_->setObjectName (QStringLiteral ("simple_color_presets_button"));
  presets_button_->setAutoDefault (false);
  auto * presets_menu = new QMenu {presets_button_};
  auto add_preset = [&] (QString const& label, DecodeHighlightingModel::ColorPreset const& preset) {
    connect (presets_menu->addAction (label), &QAction::triggered, this, [this, preset] {
      apply_color_preset (preset);
    });
  };
  add_preset (tr ("Default 1"), DecodeHighlightingModel::default_color_preset ());
  add_preset (tr ("Default 2"), DecodeHighlightingModel::default2_color_preset ());
  add_preset (tr ("Red-Green Color Vision"), DecodeHighlightingModel::red_green_color_vision_preset ());
  add_preset (tr ("Blue-Yellow Color Vision"), DecodeHighlightingModel::blue_yellow_color_vision_preset ());
  add_preset (tr ("High Contrast"), DecodeHighlightingModel::high_contrast_color_preset ());
  add_preset (tr ("Dark Shack"), DecodeHighlightingModel::dark_shack_color_preset ());
  add_preset (tr ("Solarized"), DecodeHighlightingModel::solarized_color_preset ());
  add_preset (tr ("Monochrome"), DecodeHighlightingModel::monochrome_color_preset ());
  presets_button_->setMenu (presets_menu);

  reset_colors_button_ = new QPushButton {tr ("Reset Colors"), notice_group};
  reset_colors_button_->setObjectName (QStringLiteral ("simple_reset_colors_button"));
  reset_colors_button_->setAutoDefault (false);
  auto * reset_menu = new QMenu {reset_colors_button_};
  connect (reset_menu->addAction (tr ("Reset to Default 1")), &QAction::triggered, this, [this] { reset_colors (false); });
  connect (reset_menu->addAction (tr ("Reset to Default 2")), &QAction::triggered, this, [this] { reset_colors (true); });
  reset_colors_button_->setMenu (reset_menu);

  hl_toolbar->addWidget (move_up_button_);
  hl_toolbar->addWidget (move_down_button_);
  hl_toolbar->addWidget (edit_color_button_);
  hl_toolbar->addStretch (1);
  hl_toolbar->addWidget (presets_button_);
  hl_toolbar->addWidget (reset_colors_button_);
  notice_layout->addLayout (hl_toolbar);

  // Wanted lists & DX Call/Grid/QSY
  auto * extras_grid = new QGridLayout;
  extras_grid->setHorizontalSpacing (8);
  extras_grid->setVerticalSpacing (4);
  extras_grid->setColumnStretch (1, 1);

  int row = 0;
  extras_grid->addWidget (new QLabel {tr ("Wanted list 1 (Orange):"), notice_group}, row, 0);
  wanted_orange_summary_ = new QLabel {notice_group};
  extras_grid->addWidget (wanted_orange_summary_, row, 1);
  auto * edit_orange = new QPushButton {tr ("Edit…"), notice_group};
  edit_orange->setObjectName (QStringLiteral ("simple_edit_wanted_orange_button"));
  edit_orange->setAccessibleName (tr ("Edit Wanted list 1 (Orange)"));
  edit_orange->setAutoDefault (false);
  wanted_orange_color_ = new QCheckBox {tr ("Color"), notice_group};
  wanted_orange_color_->setObjectName (QStringLiteral ("simple_wanted_orange_color_check"));
  wanted_orange_color_->setAccessibleName (tr ("Highlight Wanted list 1 (Orange)"));
  wanted_orange_sound_ = new QCheckBox {tr ("Sound"), notice_group};
  wanted_orange_sound_->setObjectName (QStringLiteral ("simple_wanted_orange_sound_check"));
  wanted_orange_sound_->setAccessibleName (tr ("Play sound for Wanted list 1 (Orange)"));
  extras_grid->addWidget (edit_orange, row, 2);
  extras_grid->addWidget (wanted_orange_color_, row, 3);
  extras_grid->addWidget (wanted_orange_sound_, row, 4);
  ++row;

  extras_grid->addWidget (new QLabel {tr ("Wanted list 2 (Blue):"), notice_group}, row, 0);
  wanted_blue_summary_ = new QLabel {notice_group};
  extras_grid->addWidget (wanted_blue_summary_, row, 1);
  auto * edit_blue = new QPushButton {tr ("Edit…"), notice_group};
  edit_blue->setObjectName (QStringLiteral ("simple_edit_wanted_blue_button"));
  edit_blue->setAccessibleName (tr ("Edit Wanted list 2 (Blue)"));
  edit_blue->setAutoDefault (false);
  wanted_blue_color_ = new QCheckBox {tr ("Color"), notice_group};
  wanted_blue_color_->setObjectName (QStringLiteral ("simple_wanted_blue_color_check"));
  wanted_blue_color_->setAccessibleName (tr ("Highlight Wanted list 2 (Blue)"));
  wanted_blue_sound_ = new QCheckBox {tr ("Sound"), notice_group};
  wanted_blue_sound_->setObjectName (QStringLiteral ("simple_wanted_blue_sound_check"));
  wanted_blue_sound_->setAccessibleName (tr ("Play sound for Wanted list 2 (Blue)"));
  extras_grid->addWidget (edit_blue, row, 2);
  extras_grid->addWidget (wanted_blue_color_, row, 3);
  extras_grid->addWidget (wanted_blue_sound_, row, 4);
  ++row;

  extras_grid->addWidget (new QLabel {tr ("Selected DX Call & Grid:"), notice_group}, row, 0);
  auto * dx_row = new QHBoxLayout;
  dx_row->setContentsMargins (0, 0, 0, 0);
  dx_call_highlight_ = new QCheckBox {tr ("Highlight DX Call"), notice_group};
  dx_call_highlight_->setObjectName (QStringLiteral ("simple_dx_call_highlight_check"));
  dx_grid_highlight_ = new QCheckBox {tr ("Highlight DX Grid"), notice_group};
  dx_grid_highlight_->setObjectName (QStringLiteral ("simple_dx_grid_highlight_check"));
  dx_row->addWidget (dx_call_highlight_);
  dx_row->addWidget (dx_grid_highlight_);
  dx_row->addStretch (1);
  extras_grid->addLayout (dx_row, row, 1, 1, 3);
  dx_call_sound_ = new QCheckBox {tr ("Sound"), notice_group};
  dx_call_sound_->setObjectName (QStringLiteral ("simple_dx_call_sound_check"));
  dx_call_sound_->setAccessibleName (tr ("Play sound for selected DX Call"));
  extras_grid->addWidget (dx_call_sound_, row, 4);
  ++row;

  extras_grid->addWidget (new QLabel {tr ("QSY message received:"), notice_group}, row, 0);
  qsy_sound_ = new QCheckBox {tr ("Sound"), notice_group};
  qsy_sound_->setObjectName (QStringLiteral ("simple_qsy_sound_check"));
  qsy_sound_->setAccessibleName (tr ("Play sound when a QSY message is received"));
  extras_grid->addWidget (qsy_sound_, row, 4);
  notice_layout->addLayout (extras_grid);
  body->addWidget (notice_group);

  auto * hide_group = new QGroupBox {tr ("Filters && Hidden Stations"), content};
  hide_group->setObjectName (QStringLiteral ("what_to_hide_group"));
  auto * hide_layout = new QVBoxLayout {hide_group};
  hide_layout->setContentsMargins (8, 6, 8, 6);
  hide_layout->setSpacing (4);

  auto * worked_grid = new QGridLayout;
  worked_grid->setHorizontalSpacing (8);
  worked_grid->setVerticalSpacing (4);
  worked_grid->setColumnStretch (1, 1);

  auto * b4_label = new QLabel {tr ("Worked before on this band:"), hide_group};
  worked_b4_combo_ = new QComboBox {hide_group};
  worked_b4_combo_->setObjectName (QStringLiteral ("simple_worked_b4_combo"));
  worked_b4_combo_->setAccessibleName (tr ("Worked before on this band action"));
  worked_b4_combo_->addItem (tr ("Show normally"));
  worked_b4_combo_->addItem (tr ("Keep visible, skip auto-calling"));
  worked_b4_combo_->addItem (tr ("Hide (and skip auto-calling)"));
  b4_label->setBuddy (worked_b4_combo_);
  worked_b4_mark_ = new QCheckBox {tr ("Mark callsign"), hide_group};
  worked_b4_mark_->setObjectName (QStringLiteral ("simple_worked_b4_mark_check"));
  worked_b4_mark_->setAccessibleName (tr ("Mark callsigns worked before on this band"));
  worked_grid->addWidget (b4_label, 0, 0);
  worked_grid->addWidget (worked_b4_combo_, 0, 1);
  worked_grid->addWidget (worked_b4_mark_, 0, 2);

  auto * today_label = new QLabel {tr ("Worked today (UTC):"), hide_group};
  worked_today_combo_ = new QComboBox {hide_group};
  worked_today_combo_->setObjectName (QStringLiteral ("simple_worked_today_combo"));
  worked_today_combo_->setAccessibleName (tr ("Worked today action"));
  worked_today_combo_->addItem (tr ("Show normally"));
  worked_today_combo_->addItem (tr ("Keep visible, skip auto-calling"));
  worked_today_combo_->addItem (tr ("Hide (and skip auto-calling)"));
  today_label->setBuddy (worked_today_combo_);
  worked_today_mark_ = new QCheckBox {tr ("Mark callsign"), hide_group};
  worked_today_mark_->setObjectName (QStringLiteral ("simple_worked_today_mark_check"));
  worked_today_mark_->setAccessibleName (tr ("Mark callsigns worked today"));
  worked_today_yesterday_ = new QCheckBox {tr ("Include yesterday"), hide_group};
  worked_today_yesterday_->setObjectName (QStringLiteral ("simple_worked_today_yesterday_check"));
  worked_grid->addWidget (today_label, 1, 0);
  worked_grid->addWidget (worked_today_combo_, 1, 1);
  worked_grid->addWidget (worked_today_mark_, 1, 2);
  worked_grid->addWidget (worked_today_yesterday_, 1, 3);
  hide_layout->addLayout (worked_grid);

  auto * cont_row = new QHBoxLayout;
  cont_row->setSpacing (8);
  cont_row->addWidget (new QLabel {tr ("Hide continents:"), hide_group});
  for (std::size_t i = 0; i < kContinents.size (); ++i)
    {
      auto * cb = new QCheckBox {QString::fromLatin1 (kContinents[i].code), hide_group};
      cb->setObjectName (QStringLiteral ("simple_continent_") + QLatin1String (kContinents[i].code));
      cb->setToolTip (tr ("Hide stations from %1").arg (tr (kContinents[i].name)));
      cb->setAccessibleName (tr ("Hide %1").arg (tr (kContinents[i].name)));
      continent_checks_[i] = cb;
      cont_row->addWidget (cb);
    }
  cont_row->addStretch (1);
  hide_layout->addLayout (cont_row);

  auto * lists_grid = new QGridLayout;
  lists_grid->setHorizontalSpacing (8);
  lists_grid->setVerticalSpacing (4);
  lists_grid->setColumnStretch (1, 1);
  int lrow = 0;

  lists_grid->addWidget (new QLabel {tr ("Countries / Territories:"), hide_group}, lrow, 0);
  countries_summary_ = new QLabel {hide_group};
  auto * edit_countries_btn = new QPushButton {tr ("Edit…"), hide_group};
  edit_countries_btn->setObjectName (QStringLiteral ("simple_edit_countries_button"));
  edit_countries_btn->setAccessibleName (tr ("Edit Countries / Territories"));
  edit_countries_btn->setAutoDefault (false);
  lists_grid->addWidget (countries_summary_, lrow, 1);
  lists_grid->addWidget (edit_countries_btn, lrow, 2);
  ++lrow;

  lists_grid->addWidget (new QLabel {tr ("Hidden stations:"), hide_group}, lrow, 0);
  hidden_stations_summary_ = new QLabel {hide_group};
  hidden_stations_summary_->setObjectName (QStringLiteral ("simple_hidden_stations_summary"));
  auto * edit_hidden_btn = new QPushButton {tr ("Edit…"), hide_group};
  edit_hidden_btn->setObjectName (QStringLiteral ("simple_edit_hidden_stations_button"));
  edit_hidden_btn->setAccessibleName (tr ("Edit Hidden stations"));
  edit_hidden_btn->setAutoDefault (false);
  lists_grid->addWidget (hidden_stations_summary_, lrow, 1);
  lists_grid->addWidget (edit_hidden_btn, lrow, 2);
  ++lrow;

  blacklist_check_ = new QCheckBox {tr ("Hide messages containing (Blacklist):"), hide_group};
  blacklist_check_->setObjectName (QStringLiteral ("simple_blacklist_check"));
  blacklist_summary_ = new QLabel {hide_group};
  auto * edit_blacklist_btn = new QPushButton {tr ("Edit…"), hide_group};
  edit_blacklist_btn->setObjectName (QStringLiteral ("simple_edit_blacklist_button"));
  edit_blacklist_btn->setAccessibleName (tr ("Edit Blacklist"));
  edit_blacklist_btn->setAutoDefault (false);
  lists_grid->addWidget (blacklist_check_, lrow, 0);
  lists_grid->addWidget (blacklist_summary_, lrow, 1);
  lists_grid->addWidget (edit_blacklist_btn, lrow, 2);
  ++lrow;

  whitelist_check_ = new QCheckBox {tr ("Show only messages containing (Whitelist):"), hide_group};
  whitelist_check_->setObjectName (QStringLiteral ("simple_whitelist_check"));
  whitelist_summary_ = new QLabel {hide_group};
  auto * edit_whitelist_btn = new QPushButton {tr ("Edit…"), hide_group};
  edit_whitelist_btn->setObjectName (QStringLiteral ("simple_edit_whitelist_button"));
  edit_whitelist_btn->setAccessibleName (tr ("Edit Whitelist"));
  edit_whitelist_btn->setAutoDefault (false);
  whitelist_mark_ = new QCheckBox {tr ("Mark sender"), hide_group};
  whitelist_mark_->setObjectName (QStringLiteral ("simple_whitelist_mark_check"));
  whitelist_sound_ = new QCheckBox {tr ("Sound"), hide_group};
  whitelist_sound_->setObjectName (QStringLiteral ("simple_whitelist_sound_check"));
  whitelist_sound_->setAccessibleName (tr ("Play sound for Whitelist matches"));
  lists_grid->addWidget (whitelist_check_, lrow, 0);
  lists_grid->addWidget (whitelist_summary_, lrow, 1);
  lists_grid->addWidget (edit_whitelist_btn, lrow, 2);
  lists_grid->addWidget (whitelist_mark_, lrow, 3);
  lists_grid->addWidget (whitelist_sound_, lrow, 4);
  ++lrow;

  always_pass_check_ = new QCheckBox {tr ("Always show messages containing (Always Pass):"), hide_group};
  always_pass_check_->setObjectName (QStringLiteral ("simple_always_pass_check"));
  always_pass_summary_ = new QLabel {hide_group};
  auto * edit_pass_btn = new QPushButton {tr ("Edit…"), hide_group};
  edit_pass_btn->setObjectName (QStringLiteral ("simple_edit_always_pass_button"));
  edit_pass_btn->setAccessibleName (tr ("Edit Always Pass"));
  edit_pass_btn->setAutoDefault (false);
  lists_grid->addWidget (always_pass_check_, lrow, 0);
  lists_grid->addWidget (always_pass_summary_, lrow, 1);
  lists_grid->addWidget (edit_pass_btn, lrow, 2);
  hide_layout->addLayout (lists_grid);

  auto * opts_row = new QHBoxLayout;
  auto * scope_label = new QLabel {tr ("Match keywords in:"), hide_group};
  keyword_scope_combo_ = new QComboBox {hide_group};
  keyword_scope_combo_->setObjectName (QStringLiteral ("simple_keyword_scope_combo"));
  keyword_scope_combo_->addItem (tr ("Anywhere in message"));
  keyword_scope_combo_->addItem (tr ("Sending callsign starts with"));
  scope_label->setBuddy (keyword_scope_combo_);
  auto_calling_only_check_ = new QCheckBox {tr ("Apply worked, keyword && area filters to auto-calling only"), hide_group};
  auto_calling_only_check_->setToolTip (
    tr ("Keep Band Activity rows visible while still applying worked-station, continent, country, Blacklist, and Whitelist filters to Wait & Pounce, Best S+P, and automatic CQ replies."));
  auto_calling_only_check_->setObjectName (QStringLiteral ("simple_auto_calling_only_check"));
  opts_row->addWidget (scope_label);
  opts_row->addWidget (keyword_scope_combo_);
  opts_row->addSpacing (12);
  opts_row->addWidget (auto_calling_only_check_);
  opts_row->addStretch (1);
  hide_layout->addLayout (opts_row);

  keep_callers_visible_check_ = new QCheckBox {
    tr ("Always show stations calling me"), hide_group};
  keep_callers_visible_check_->setToolTip (
    tr ("Keep messages addressed to your callsign visible through worked-station, area, CQ-only, and custom hide filters."));
  keep_callers_visible_check_->setObjectName (QStringLiteral ("simple_keep_callers_visible_check"));
  show_hidden_callers_check_ = new QCheckBox {
    tr ("Still show hidden stations when they call me (muted, no auto-calling)"), hide_group};
  show_hidden_callers_check_->setToolTip (
    tr ("Shows calls from hidden stations on screen, but keeps them muted and skipped for automatic calling."));
  show_hidden_callers_check_->setObjectName (QStringLiteral ("simple_show_hidden_callers_check"));
  hide_layout->addWidget (keep_callers_visible_check_);
  hide_layout->addWidget (show_hidden_callers_check_);
  body->addWidget (hide_group);
  body->addStretch (1);

  scroll->setWidget (content);
  outer->addWidget (scroll, 1);

  // Footer
  auto * footer = new QHBoxLayout;
  footer->setSpacing (8);
  advanced_rules_button_ = new QPushButton {tr ("Advanced Rules…"), this};
  advanced_rules_button_->setObjectName (QStringLiteral ("simple_advanced_rules_button"));
  advanced_rules_button_->setAutoDefault (false);
  footer->addWidget (advanced_rules_button_);
  footer->addStretch (1);

  if (show_settings_pointers)
    {
      auto * logbook_link = new QToolButton {this};
      logbook_link->setObjectName (QStringLiteral ("simple_logbook_pointer_button"));
      logbook_link->setText (tr ("Worked-before, 73/RR73 && LoTW → Logbook"));
      logbook_link->setAutoRaise (true);
      logbook_link->setFocusPolicy (Qt::TabFocus);
      connect (logbook_link, &QToolButton::clicked, this, &SimpleDecodeSettingsWidget::openLogbookTabRequested);
      footer->addWidget (logbook_link);

      auto * adv_link = new QToolButton {this};
      adv_link->setObjectName (QStringLiteral ("simple_advanced_pointer_button"));
      adv_link->setText (tr ("CTY.dat && CALL3.TXT → Advanced"));
      adv_link->setAutoRaise (true);
      adv_link->setFocusPolicy (Qt::TabFocus);
      connect (adv_link, &QToolButton::clicked, this, &SimpleDecodeSettingsWidget::openAdvancedTabRequested);
      footer->addWidget (adv_link);
    }
  outer->addLayout (footer);

  // Connections
  connect (highlights_tree_, &QTreeWidget::itemSelectionChanged, this, &SimpleDecodeSettingsWidget::update_highlight_buttons);
  connect (highlights_tree_, &QTreeWidget::itemDoubleClicked, this, [this] (QTreeWidgetItem *, int column) {
    if (column == 0) edit_selected_color ();
  });
  connect (highlights_tree_, &QTreeWidget::itemChanged, this, [this] (QTreeWidgetItem * item, int column) {
    if (syncing_ || !item) return;
    auto const type = row_highlight (*item);
    if (column == 1)
      {
        auto const color = std::find_if (builtins_.colors.begin (), builtins_.colors.end (),
                                        [type] (auto const& info) { return info.type_ == type; });
        if (color != builtins_.colors.end ()) color->enabled_ = item->checkState (1) == Qt::Checked;
      }
    else if (column == 2)
      {
        auto const key = DecodeRules::builtin_alert_key (type);
        if (key.isEmpty ()) return;
        builtins_.options.insert (key, item->checkState (2) == Qt::Checked);
        update_audio_off_banner ();
      }
  });
  connect (move_up_button_, &QPushButton::clicked, this, [this] { move_highlight_row (-1); });
  connect (move_down_button_, &QPushButton::clicked, this, [this] { move_highlight_row (+1); });
  connect (edit_color_button_, &QPushButton::clicked, this, &SimpleDecodeSettingsWidget::edit_selected_color);

  auto bind_bool = [this] (QCheckBox * box, QString const& key, bool updates_audio = false) {
    connect (box, &QCheckBox::toggled, this, [this, key, updates_audio] (bool checked) {
      if (syncing_) return;
      builtins_.options.insert (key, checked);
      if (updates_audio) update_audio_off_banner ();
      update_summaries ();
    });
  };
  bind_bool (wanted_orange_color_, QStringLiteral ("HighlightOrange"));
  bind_bool (wanted_orange_sound_, QStringLiteral ("WantedOrange"), true);
  bind_bool (wanted_blue_color_, QStringLiteral ("HighlightBlue"));
  bind_bool (wanted_blue_sound_, QStringLiteral ("WantedBlue"), true);
  bind_bool (dx_call_highlight_, QStringLiteral ("highlight_DXcall"));
  bind_bool (dx_grid_highlight_, QStringLiteral ("highlight_DXgrid"));
  bind_bool (dx_call_sound_, QStringLiteral ("alert_DXcall"), true);
  bind_bool (qsy_sound_, QStringLiteral ("alert_QSYmessage"), true);

  bind_bool (worked_b4_mark_, QStringLiteral ("HighlightB4"));
  bind_bool (worked_today_mark_, QStringLiteral ("HighlightToday"));
  bind_bool (worked_today_yesterday_, QStringLiteral ("TwoDays"));
  for (std::size_t i = 0; i < kContinents.size (); ++i)
    bind_bool (continent_checks_[i], QString::fromLatin1 (kContinents[i].key));
  bind_bool (blacklist_check_, QStringLiteral ("Blacklisted"));
  bind_bool (whitelist_check_, QStringLiteral ("Whitelisted"));
  bind_bool (whitelist_mark_, QStringLiteral ("HighlightWhitelistEntries"));
  bind_bool (whitelist_sound_, QStringLiteral ("WantedWhitelist"), true);
  bind_bool (always_pass_check_, QStringLiteral ("AlwaysPass"));
  bind_bool (auto_calling_only_check_, QStringLiteral ("FiltersForWaitAndPounceOnly"));
  bind_bool (keep_callers_visible_check_, QStringLiteral ("KeepCallersVisible"));
  bind_bool (show_hidden_callers_check_, QStringLiteral ("ShowHiddenCallers"));

  connect (worked_b4_combo_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int idx) {
    if (syncing_) return;
    builtins_.options.insert (QStringLiteral ("HideB4"), idx == 2);
    builtins_.options.insert (QStringLiteral ("IgnoreB4"), idx == 1);
  });
  connect (worked_today_combo_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int idx) {
    if (syncing_) return;
    builtins_.options.insert (QStringLiteral ("HideToday"), idx == 2);
    builtins_.options.insert (QStringLiteral ("IgnoreToday"), idx == 1);
  });
  connect (keyword_scope_combo_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int idx) {
    if (syncing_) return;
    builtins_.options.insert (QStringLiteral ("FiltersForWord2"), idx == 1);
  });

  connect (edit_orange, &QPushButton::clicked, this, [this] {
    edit_wanted_list (tr ("Wanted list 1 (Orange)"), QStringLiteral ("HighlightOrangeCallsigns"),
                      QStringLiteral ("HighlightOrange"), QStringLiteral ("WantedOrange"));
  });
  connect (edit_blue, &QPushButton::clicked, this, [this] {
    edit_wanted_list (tr ("Wanted list 2 (Blue)"), QStringLiteral ("HighlightBlueCallsigns"),
                      QStringLiteral ("HighlightBlue"), QStringLiteral ("WantedBlue"));
  });
  connect (edit_countries_btn, &QPushButton::clicked, this, &SimpleDecodeSettingsWidget::edit_countries);
  connect (edit_hidden_btn, &QPushButton::clicked, this, &SimpleDecodeSettingsWidget::edit_hidden_stations);
  connect (edit_blacklist_btn, &QPushButton::clicked, this, [this] {
    edit_keyword_list (tr ("Hide messages containing (Blacklist)"),
                       tr ("Hide decodes containing any of these words or callsigns (comma- or newline-separated):"),
                       QStringLiteral ("Blacklist"), QStringLiteral ("Blacklisted"));
  });
  connect (edit_whitelist_btn, &QPushButton::clicked, this, [this] {
    edit_keyword_list (tr ("Show only messages containing (Whitelist)"),
                       tr ("Show only decodes matching one of these words or callsigns (comma- or newline-separated):"),
                       QStringLiteral ("Whitelist"), QStringLiteral ("Whitelisted"),
                       QStringLiteral ("HighlightWhitelistEntries"), QStringLiteral ("WantedWhitelist"));
  });
  connect (edit_pass_btn, &QPushButton::clicked, this, [this] {
    edit_keyword_list (tr ("Always show messages containing (Always Pass)"),
                       tr ("Always show decodes containing these words or callsigns, overriding Blacklist and Whitelist:"),
                       QStringLiteral ("Pass"), QStringLiteral ("AlwaysPass"));
  });
  connect (advanced_rules_button_, &QPushButton::clicked, this, &SimpleDecodeSettingsWidget::openAdvancedRulesRequested);
}

bool SimpleDecodeSettingsWidget::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == highlights_tree_ && event->type () == QEvent::KeyPress)
    {
      auto const * key_event = static_cast<QKeyEvent const *> (event);
      auto const key = key_event->key ();
      auto * item = highlights_tree_->currentItem ();
      if (item && (key == Qt::Key_Left || key == Qt::Key_Right))
        {
          int const col = highlights_tree_->currentColumn ();
          int const next = qBound (0, col + (key == Qt::Key_Right ? 1 : -1), highlights_tree_->columnCount () - 1);
          if (next != col) highlights_tree_->setCurrentItem (item, next);
          return true;
        }
      if (item && (key == Qt::Key_Space || key == Qt::Key_Select))
        {
          int col = highlights_tree_->currentColumn ();
          if (col == 0)
            col = item->data (1, Qt::CheckStateRole).isValid () ? 1 : 2;
          if ((col == 1 || col == 2) && item->data (col, Qt::CheckStateRole).isValid ())
            {
              item->setCheckState (col, item->checkState (col) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
              return true;
            }
        }
    }
  if (watched == highlights_tree_->viewport () && event->type () == QEvent::Drop)
    {
      bool const handled = QWidget::eventFilter (watched, event);
      // Defer reading the new visual order until QTreeWidget finishes the internal move.
      QMetaObject::invokeMethod (this, &SimpleDecodeSettingsWidget::sync_colors_from_tree_order, Qt::QueuedConnection);
      return handled;
    }
  return QWidget::eventFilter (watched, event);
}

void SimpleDecodeSettingsWidget::reset (DecodeRules::BuiltinRuleSettings const& builtins,
                                        int custom_rule_count,
                                        bool audio_enabled,
                                        QFont const& decode_font,
                                        bool show_paused_migration_notice)
{
  builtins_ = builtins;
  custom_rule_count_ = custom_rule_count;
  audio_enabled_ = audio_enabled;
  decode_font_ = decode_font;
  show_paused_migration_notice_ = show_paused_migration_notice;
  sync_ui_from_builtins ();
}

void SimpleDecodeSettingsWidget::set_custom_rule_count (int count)
{
  custom_rule_count_ = count;
  advanced_rules_button_->setText (custom_rule_count_ > 0
    ? tr ("Advanced Rules (%1 active)…").arg (custom_rule_count_)
    : tr ("Advanced Rules…"));
}

void SimpleDecodeSettingsWidget::set_audio_enabled (bool enabled)
{
  audio_enabled_ = enabled;
  update_audio_off_banner ();
}

void SimpleDecodeSettingsWidget::set_decode_font (QFont const& font)
{
  decode_font_ = font;
  rebuild_highlights_tree (highlights_tree_->currentIndex ().row ());
}

void SimpleDecodeSettingsWidget::refresh_theme ()
{
  rebuild_highlights_tree (highlights_tree_->currentIndex ().row ());
}

void SimpleDecodeSettingsWidget::sync_ui_from_builtins ()
{
  syncing_ = true;
  auto const en = [this] (char const * key) { return builtins_.enabled (QLatin1String (key)); };

  rebuild_highlights_tree (0);

  wanted_orange_color_->setChecked (en ("HighlightOrange"));
  wanted_orange_sound_->setChecked (en ("WantedOrange"));
  wanted_blue_color_->setChecked (en ("HighlightBlue"));
  wanted_blue_sound_->setChecked (en ("WantedBlue"));
  dx_call_highlight_->setChecked (en ("highlight_DXcall"));
  dx_grid_highlight_->setChecked (en ("highlight_DXgrid"));
  dx_call_sound_->setChecked (en ("alert_DXcall"));
  qsy_sound_->setChecked (en ("alert_QSYmessage"));

  worked_b4_combo_->setCurrentIndex (en ("HideB4") ? 2 : en ("IgnoreB4") ? 1 : 0);
  worked_b4_mark_->setChecked (en ("HighlightB4"));
  worked_today_combo_->setCurrentIndex (en ("HideToday") ? 2 : en ("IgnoreToday") ? 1 : 0);
  worked_today_mark_->setChecked (en ("HighlightToday"));
  worked_today_yesterday_->setChecked (en ("TwoDays"));

  for (std::size_t i = 0; i < kContinents.size (); ++i)
    continent_checks_[i]->setChecked (en (kContinents[i].key));

  blacklist_check_->setChecked (en ("Blacklisted"));
  whitelist_check_->setChecked (en ("Whitelisted"));
  whitelist_mark_->setChecked (en ("HighlightWhitelistEntries"));
  whitelist_sound_->setChecked (en ("WantedWhitelist"));
  always_pass_check_->setChecked (en ("AlwaysPass"));

  keyword_scope_combo_->setCurrentIndex (en ("FiltersForWord2") ? 1 : 0);
  auto_calling_only_check_->setChecked (en ("FiltersForWaitAndPounceOnly"));
  keep_callers_visible_check_->setChecked (en ("KeepCallersVisible"));
  show_hidden_callers_check_->setChecked (en ("ShowHiddenCallers"));

  set_custom_rule_count (custom_rule_count_);
  update_summaries ();
  update_audio_off_banner ();
  syncing_ = false;
}

void SimpleDecodeSettingsWidget::rebuild_highlights_tree (int select_row)
{
  QSignalBlocker const blocker {highlights_tree_};
  highlights_tree_->clear ();
  auto append_row = [this] (Highlight type) {
    auto * item = new QTreeWidgetItem (highlights_tree_);
    item->setFlags (Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setData (0, Qt::UserRole, static_cast<int> (type));
    item->setText (0, row_display_label (type));
    item->setFont (0, decode_font_);
    auto const sound = DecodeRules::builtin_alert_key (type);
    if (!sound.isEmpty ())
      {
        item->setCheckState (2, builtins_.enabled (sound) ? Qt::Checked : Qt::Unchecked);
        item->setData (2, Qt::AccessibleTextRole, tr ("Sound for %1").arg (row_display_label (type)));
      }
    else
      {
        item->setText (2, QStringLiteral ("—"));
        item->setData (2, Qt::AccessibleTextRole, tr ("Not available"));
        item->setTextAlignment (2, Qt::AlignCenter);
      }
    return item;
  };
  for (auto const& info : builtins_.colors)
    {
      auto * item = append_row (info.type_);
      item->setFlags (item->flags () | Qt::ItemIsDragEnabled);
      auto const resolved = Theme::renderText (DecodeHighlightingModel::presentation (info));
      if (resolved.background.isValid ()) item->setBackground (0, resolved.background);
      if (resolved.foreground.isValid ()) item->setForeground (0, resolved.foreground);
      item->setCheckState (1, info.enabled_ ? Qt::Checked : Qt::Unchecked);
      item->setData (1, Qt::AccessibleTextRole, tr ("Color for %1").arg (row_display_label (info.type_)));
    }
  auto const types = QMetaEnum::fromType<Highlight> ();
  for (int i = 0; i < types.keyCount (); ++i)
    {
      auto const type = static_cast<Highlight> (types.value (i));
      if (DecodeRules::builtin_alert_key (type).isEmpty ()
          || std::any_of (builtins_.colors.cbegin (), builtins_.colors.cend (),
                          [type] (auto const& info) { return info.type_ == type; }))
        continue;
      auto * item = append_row (type);
      item->setText (1, QStringLiteral ("—"));
      item->setData (1, Qt::AccessibleTextRole, tr ("Not available"));
      item->setTextAlignment (1, Qt::AlignCenter);
    }
  if (select_row >= 0 && select_row < highlights_tree_->topLevelItemCount ())
    highlights_tree_->setCurrentItem (highlights_tree_->topLevelItem (select_row));
  update_highlight_buttons ();
}

void SimpleDecodeSettingsWidget::sync_colors_from_tree_order ()
{
  DecodeHighlightingModel::HighlightItems reordered;
  reordered.reserve (builtins_.colors.size ());
  int selected_color {-1};
  auto const * current = highlights_tree_->currentItem ();
  std::function<void (QTreeWidgetItem const *)> collect = [&] (QTreeWidgetItem const * item) {
    auto const type = row_highlight (*item);
    auto it = std::find_if (builtins_.colors.cbegin (), builtins_.colors.cend (),
                            [type] (auto const& info) { return info.type_ == type; });
    if (it != builtins_.colors.cend ())
      {
        if (item == current) selected_color = reordered.size ();
        reordered.append (*it);
      }
    for (int child = 0; child < item->childCount (); ++child)
      collect (item->child (child));
  };
  for (int i = 0; i < highlights_tree_->topLevelItemCount (); ++i)
    collect (highlights_tree_->topLevelItem (i));
  if (reordered.size () == builtins_.colors.size ())
    builtins_.colors = std::move (reordered);
  rebuild_highlights_tree (selected_color);
}

void SimpleDecodeSettingsWidget::move_highlight_row (int delta)
{
  auto const * item = highlights_tree_->currentItem ();
  if (!item) return;
  auto const type = row_highlight (*item);
  auto const it = std::find_if (builtins_.colors.cbegin (), builtins_.colors.cend (),
                                [type] (auto const& info) { return info.type_ == type; });
  if (it == builtins_.colors.cend ()) return;
  int const row = static_cast<int> (std::distance (builtins_.colors.cbegin (), it));
  int const target = row + delta;
  if (target < 0 || target >= builtins_.colors.size ()) return;
  builtins_.colors.swapItemsAt (row, target);
  rebuild_highlights_tree (target);
}

void SimpleDecodeSettingsWidget::edit_selected_color ()
{
  if (Theme::nightRendering ()) return;
  auto const * item = highlights_tree_->currentItem ();
  if (!item) return;
  auto const type = row_highlight (*item);
  auto it = std::find_if (builtins_.colors.begin (), builtins_.colors.end (),
                          [type] (auto const& info) { return info.type_ == type; });
  if (it == builtins_.colors.end ()) return;
  int const row = static_cast<int> (std::distance (builtins_.colors.begin (), it));
  auto& info = *it;

  QMenu menu {this};
  auto * set_bg = menu.addAction (tr ("Background color…"));
  auto * set_fg = menu.addAction (tr ("Foreground color…"));
  menu.addSeparator ();
  auto * clear_bg = menu.addAction (tr ("Clear background"));
  auto * clear_fg = menu.addAction (tr ("Clear foreground"));
  menu.addSeparator ();
  auto * reset_row = menu.addAction (tr ("Reset row to Default 1"));

  auto * chosen = menu.exec (edit_color_button_->mapToGlobal (QPoint {0, edit_color_button_->height ()}));
  if (!chosen) return;

  if (chosen == set_bg)
    {
      auto const initial = info.background_.style () != Qt::NoBrush ? info.background_.color () : Qt::white;
      auto const color = QColorDialog::getColor (initial, this, tr ("Choose background color"));
      if (color.isValid ()) info.background_ = QBrush {color};
    }
  else if (chosen == set_fg)
    {
      auto const initial = info.foreground_.style () != Qt::NoBrush ? info.foreground_.color () : Qt::black;
      auto const color = QColorDialog::getColor (initial, this, tr ("Choose foreground color"));
      if (color.isValid ()) info.foreground_ = QBrush {color};
    }
  else if (chosen == clear_bg)
    {
      info.background_ = Qt::NoBrush;
    }
  else if (chosen == clear_fg)
    {
      info.foreground_ = Qt::NoBrush;
    }
  else if (chosen == reset_row)
    {
      auto const& defaults = DecodeHighlightingModel::default_items ();
      auto def_it = std::find_if (defaults.cbegin (), defaults.cend (),
                                  [t = info.type_] (auto const& d) { return d.type_ == t; });
      if (def_it != defaults.cend ())
        {
          info.background_ = def_it->background_;
          info.foreground_ = def_it->foreground_;
        }
    }
  rebuild_highlights_tree (row);
}

void SimpleDecodeSettingsWidget::apply_color_preset (DecodeHighlightingModel::ColorPreset const& preset)
{
  if (Theme::nightRendering ()) return;
  for (auto& info : builtins_.colors)
    {
      auto it = std::find_if (preset.cbegin (), preset.cend (),
                              [t = info.type_] (auto const& p) { return p.type_ == t; });
      if (it != preset.cend ())
        {
          info.background_ = it->background_;
          info.foreground_ = it->foreground_;
        }
    }
  rebuild_highlights_tree (highlights_tree_->currentIndex ().row ());
}

void SimpleDecodeSettingsWidget::reset_colors (bool default2)
{
  if (Theme::nightRendering ()) return;
  auto const target_name = default2 ? tr ("Default 2") : tr ("Default 1");
  if (MessageBox::query_message (
        this, tr ("Reset Highlight Colors"),
        tr ("Reset all highlight colors, priority order, and Color checkboxes to %1?").arg (target_name),
        {}, MessageBox::Yes | MessageBox::No, MessageBox::No) != MessageBox::Yes)
    return;
  builtins_.colors = default2 ? DecodeHighlightingModel::default_items2 ()
                              : DecodeHighlightingModel::default_items ();
  rebuild_highlights_tree (0);
}

void SimpleDecodeSettingsWidget::update_highlight_buttons ()
{
  auto const * item = highlights_tree_->currentItem ();
  int row {-1};
  if (item)
    {
      auto const type = row_highlight (*item);
      auto const it = std::find_if (builtins_.colors.cbegin (), builtins_.colors.cend (),
                                    [type] (auto const& info) { return info.type_ == type; });
      if (it != builtins_.colors.cend ())
        row = static_cast<int> (std::distance (builtins_.colors.cbegin (), it));
    }
  bool const color_selected = row >= 0;
  bool const can_edit_colors = !Theme::nightRendering ();
  move_up_button_->setEnabled (color_selected && row > 0);
  move_down_button_->setEnabled (color_selected && row + 1 < builtins_.colors.size ());
  edit_color_button_->setEnabled (color_selected && can_edit_colors);
  presets_button_->setEnabled (can_edit_colors);
  reset_colors_button_->setEnabled (can_edit_colors);
}

void SimpleDecodeSettingsWidget::update_audio_off_banner ()
{
  bool any_sound = builtins_.enabled (QStringLiteral ("WantedOrange"))
    || builtins_.enabled (QStringLiteral ("WantedBlue"))
    || builtins_.enabled (QStringLiteral ("WantedWhitelist"))
    || builtins_.enabled (QStringLiteral ("alert_DXcall"))
    || builtins_.enabled (QStringLiteral ("alert_QSYmessage"));
  auto const types = QMetaEnum::fromType<Highlight> ();
  for (int i = 0; !any_sound && i < types.keyCount (); ++i)
    {
      auto const key = DecodeRules::builtin_alert_key (static_cast<Highlight> (types.value (i)));
      any_sound = !key.isEmpty () && builtins_.enabled (key);
    }
  audio_off_banner_->setVisible (!audio_enabled_ && any_sound);
}

void SimpleDecodeSettingsWidget::update_summaries ()
{
  wanted_orange_summary_->setText (format_wanted_summary (builtins_.text (QStringLiteral ("HighlightOrangeCallsigns"))));
  wanted_blue_summary_->setText (format_wanted_summary (builtins_.text (QStringLiteral ("HighlightBlueCallsigns"))));

  int hidden_countries = 0;
  int marked_countries = 0;
  int named_countries = 0;
  for (int i = 1; i <= 4; ++i)
    {
      auto const name = builtins_.text (QStringLiteral ("Territory%1").arg (i)).trimmed ();
      if (!name.isEmpty ()) ++named_countries;
      if (builtins_.enabled (QStringLiteral ("HideTerritory%1").arg (i))) ++hidden_countries;
      if (builtins_.enabled (QStringLiteral ("HighlightTerritory%1").arg (i))) ++marked_countries;
    }
  if (named_countries == 0)
    countries_summary_->setText (tr ("None"));
  else
    countries_summary_->setText (tr ("%1 configured (%2 hidden, %3 marked)")
      .arg (named_countries).arg (hidden_countries).arg (marked_countries));

  int const active_hidden = builtins_.active_hidden_station_count ();
  int const active_skip_only = builtins_.active_skip_only_station_count ();
  int const paused_hidden = builtins_.paused_hidden_station_count ();
  QStringList station_summary;
  if (active_hidden > 0) station_summary << tr ("%1 hidden").arg (active_hidden);
  if (active_skip_only > 0) station_summary << tr ("%1 skip only").arg (active_skip_only);
  if (paused_hidden > 0) station_summary << tr ("%1 paused").arg (paused_hidden);
  hidden_stations_summary_->setText (station_summary.isEmpty () ? tr ("None") : station_summary.join (QStringLiteral (", ")));

  auto format_list_summary = [] (int count, bool on) {
    if (count == 0) return SimpleDecodeSettingsWidget::tr ("Empty");
    if (!on) return SimpleDecodeSettingsWidget::tr ("%1 saved, off").arg (count);
    return count == 1 ? SimpleDecodeSettingsWidget::tr ("1 entry")
                      : SimpleDecodeSettingsWidget::tr ("%1 entries").arg (count);
  };
  blacklist_summary_->setText (format_list_summary (
    count_non_empty (builtins_.entries (QStringLiteral ("Blacklist"))),
    builtins_.enabled (QStringLiteral ("Blacklisted"))));
  whitelist_summary_->setText (format_list_summary (
    count_non_empty (builtins_.entries (QStringLiteral ("Whitelist"))),
    builtins_.enabled (QStringLiteral ("Whitelisted"))));
  always_pass_summary_->setText (format_list_summary (
    count_non_empty (builtins_.entries (QStringLiteral ("Pass"))),
    builtins_.enabled (QStringLiteral ("AlwaysPass"))));
}

void SimpleDecodeSettingsWidget::edit_wanted_list (QString const& title, QString const& text_key,
                                                   QString const& color_key, QString const& sound_key)
{
  QDialog dialog {this};
  dialog.setWindowTitle (title);
  dialog.resize (520, 400);
  auto * layout = new QVBoxLayout {&dialog};

  auto * color_cb = new QCheckBox {tr ("Highlight matching callsigns / prefixes"), &dialog};
  auto * sound_cb = new QCheckBox {tr ("Play Wanted audio alert"), &dialog};
  color_cb->setChecked (builtins_.enabled (color_key));
  sound_cb->setChecked (builtins_.enabled (sound_key));
  layout->addWidget (color_cb);
  layout->addWidget (sound_cb);

  auto const initial_raw = builtins_.text (text_key);
  auto const parsed = parse_wanted_list (initial_raw);
  bool const was_empty = initial_raw.trimmed ().isEmpty ();
  bool auto_enabled = false;

  auto * error_label = new QLabel {&dialog};
  error_label->setWordWrap (true);
  Theme::setState (error_label, Theme::State::Warning);
  error_label->hide ();

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  auto * ok_btn = buttons->button (QDialogButtonBox::Ok);

  QPlainTextEdit * calls_edit {nullptr};
  QPlainTextEdit * prefixes_edit {nullptr};
  QPlainTextEdit * exclusions_edit {nullptr};
  QPlainTextEdit * raw_edit {nullptr};
  QString serialized_result = initial_raw;

  if (parsed.structured)
    {
      layout->addWidget (new QLabel {tr ("Callsigns, 4-char grids, and directed CQs (e.g. W1AW, FN42, POTA):"), &dialog});
      calls_edit = new QPlainTextEdit {parsed.calls_and_directions.join (QLatin1Char ('\n')), &dialog};
      calls_edit->setObjectName (QStringLiteral ("wanted_dialog_calls_edit"));
      calls_edit->setTabChangesFocus (true);
      layout->addWidget (calls_edit, 2);

      layout->addWidget (new QLabel {tr ("Prefixes (add * after 1 letter for compound prefixes, e.g. K*, DL, JA):"), &dialog});
      prefixes_edit = new QPlainTextEdit {parsed.prefixes.join (QLatin1Char ('\n')), &dialog};
      prefixes_edit->setObjectName (QStringLiteral ("wanted_dialog_prefixes_edit"));
      prefixes_edit->setTabChangesFocus (true);
      layout->addWidget (prefixes_edit, 1);

      layout->addWidget (new QLabel {tr ("Excluded prefixes (2–3 characters, e.g. KH6, KL, KP):"), &dialog});
      exclusions_edit = new QPlainTextEdit {parsed.exclusions.join (QLatin1Char ('\n')), &dialog};
      exclusions_edit->setObjectName (QStringLiteral ("wanted_dialog_exclusions_edit"));
      exclusions_edit->setTabChangesFocus (true);
      layout->addWidget (exclusions_edit, 1);

      std::array const initial_text {calls_edit->toPlainText (), prefixes_edit->toPlainText (), exclusions_edit->toPlainText ()};
      auto validate = [&, initial_text] {
        std::array const text {calls_edit->toPlainText (), prefixes_edit->toPlainText (), exclusions_edit->toPlainText ()};
        bool const edited = text != initial_text;
        ParsedWantedList draft;
        // Keep ';' intact in the calls/grids field so wanted_list_error() rejects pasted prefix syntax.
        draft.calls_and_directions = split_tokens (text[0], false);
        draft.prefixes = split_tokens (text[1]);
        draft.exclusions = split_tokens (text[2]);
        auto const err = edited ? wanted_list_error (draft) : QString {};
        error_label->setText (err);
        error_label->setVisible (!err.isEmpty ());
        ok_btn->setEnabled (err.isEmpty ());
        if (err.isEmpty ())
          {
            serialized_result = edited ? serialize_wanted_list (draft) : initial_raw;
            if (edited && was_empty && !auto_enabled && !color_cb->isChecked () && !sound_cb->isChecked ()
                && !serialized_result.isEmpty ())
              {
                auto_enabled = true;
                color_cb->setChecked (true);
              }
          }
      };
      connect (calls_edit, &QPlainTextEdit::textChanged, &dialog, validate);
      connect (prefixes_edit, &QPlainTextEdit::textChanged, &dialog, validate);
      connect (exclusions_edit, &QPlainTextEdit::textChanged, &dialog, validate);
      validate ();
    }
  else
    {
      auto * note = new QLabel {
        tr ("Legacy pattern: separate callsigns with commas, end prefixes with semicolons (K*;), and wrap exclusions in !KH6!."), &dialog};
      note->setWordWrap (true);
      layout->addWidget (note);
      raw_edit = new QPlainTextEdit {initial_raw, &dialog};
      raw_edit->setTabChangesFocus (true);
      layout->addWidget (raw_edit, 1);
      connect (raw_edit, &QPlainTextEdit::textChanged, &dialog, [&, initial_text = raw_edit->toPlainText ()] {
        auto const text = raw_edit->toPlainText ();
        serialized_result = text == initial_text ? initial_raw : text.trimmed ().toUpper ();
      });
    }

  layout->addWidget (error_label);
  connect (buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget (buttons);

  if (dialog.exec () != QDialog::Accepted) return;
  builtins_.options.insert (text_key, serialized_result);
  builtins_.options.insert (color_key, color_cb->isChecked ());
  builtins_.options.insert (sound_key, sound_cb->isChecked ());
  sync_ui_from_builtins ();
}

void SimpleDecodeSettingsWidget::edit_keyword_list (QString const& title, QString const& description,
                                                    QString const& list_key, QString const& enable_key,
                                                    QString const& mark_key, QString const& sound_key)
{
  QDialog dialog {this};
  dialog.setWindowTitle (title);
  dialog.resize (460, 340);
  auto * layout = new QVBoxLayout {&dialog};

  auto * enable_cb = new QCheckBox {tr ("Enable this filter"), &dialog};
  enable_cb->setObjectName (QStringLiteral ("keyword_dialog_enable_check"));
  enable_cb->setChecked (builtins_.enabled (enable_key));
  layout->addWidget (enable_cb);

  QCheckBox * mark_cb {nullptr};
  QCheckBox * sound_cb {nullptr};
  if (!mark_key.isEmpty ())
    {
      mark_cb = new QCheckBox {tr ("Mark matching sender callsigns"), &dialog};
      mark_cb->setChecked (builtins_.enabled (mark_key));
      layout->addWidget (mark_cb);
    }
  if (!sound_key.isEmpty ())
    {
      sound_cb = new QCheckBox {tr ("Play Wanted audio alert for matches"), &dialog};
      sound_cb->setChecked (builtins_.enabled (sound_key));
      layout->addWidget (sound_cb);
    }

  auto * desc_label = new QLabel {description, &dialog};
  desc_label->setWordWrap (true);
  layout->addWidget (desc_label);

  auto * edit = new QPlainTextEdit {&dialog};
  edit->setObjectName (QStringLiteral ("keyword_dialog_entries_edit"));
  edit->setTabChangesFocus (true);
  auto original = builtins_.entries (list_key);
  original.removeAll (QString {});
  bool const was_empty = original.isEmpty ();
  bool auto_enabled = false;
  auto const initial_text = original.join (QLatin1Char ('\n'));
  edit->setPlainText (initial_text);
  layout->addWidget (edit, 1);

  bool const is_whitelist = enable_key == QLatin1String ("Whitelisted");
  auto * warning_label = new QLabel {&dialog};
  warning_label->setWordWrap (true);
  Theme::setState (warning_label, Theme::State::Warning);
  warning_label->hide ();
  layout->addWidget (warning_label);

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  auto * ok_btn = buttons->button (QDialogButtonBox::Ok);
  connect (buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget (buttons);

  auto refresh_whitelist_warning = [&] {
    if (!is_whitelist) return;
    bool const empty_enabled = enable_cb->isChecked () && parse_keyword_entries (edit->toPlainText (), original).isEmpty ();
    warning_label->setText (tr ("Add at least one Whitelist word or uncheck \"Enable this filter\"; an empty Whitelist hides every decode."));
    warning_label->setVisible (empty_enabled);
    if (ok_btn) ok_btn->setEnabled (!empty_enabled);
  };

  connect (edit, &QPlainTextEdit::textChanged, &dialog, [&] {
    auto const entries = parse_keyword_entries (edit->toPlainText (), original);
    if (entries.isEmpty ())
      {
        if (is_whitelist && enable_cb->isChecked ()) enable_cb->setChecked (false);
      }
    else if (was_empty && !auto_enabled && !enable_cb->isChecked ())
      {
        auto_enabled = true;
        enable_cb->setChecked (true);
      }
    refresh_whitelist_warning ();
  });
  connect (enable_cb, &QCheckBox::toggled, &dialog, [&] { refresh_whitelist_warning (); });
  refresh_whitelist_warning ();

  if (dialog.exec () != QDialog::Accepted) return;
  if (edit->toPlainText () != initial_text)
    {
      auto entries = parse_keyword_entries (edit->toPlainText (), original);
      while (entries.size () < 12) entries << QString {};
      builtins_.options.insert (list_key, entries);
    }
  builtins_.options.insert (enable_key, enable_cb->isChecked ());
  if (mark_cb) builtins_.options.insert (mark_key, mark_cb->isChecked ());
  if (sound_cb) builtins_.options.insert (sound_key, sound_cb->isChecked ());
  sync_ui_from_builtins ();
}

void SimpleDecodeSettingsWidget::edit_countries ()
{
  QDialog dialog {this};
  dialog.setWindowTitle (tr ("Countries / Territories"));
  dialog.resize (500, 220);
  auto * layout = new QVBoxLayout {&dialog};
  auto * hint = new QLabel {
    tr ("Choose up to four DXCC/WAE country names (matching CTY.dat) to hide or mark in Band Activity:"), &dialog};
  hint->setWordWrap (true);
  layout->addWidget (hint);

  auto const country_names = country_names_provider_ ? country_names_provider_ () : QStringList {};
  auto * grid = new QGridLayout;
  grid->setColumnStretch (1, 1);
  QLineEdit * edits[4] {};
  QCheckBox * hides[4] {};
  QCheckBox * marks[4] {};
  bool auto_enabled[4] {false, false, false, false};
  for (int i = 0; i < 4; ++i)
    {
      int const n = i + 1;
      grid->addWidget (new QLabel {tr ("Country %1:").arg (n), &dialog}, i, 0);
      edits[i] = new QLineEdit {builtins_.text (QStringLiteral ("Territory%1").arg (n)), &dialog};
      edits[i]->setPlaceholderText (tr ("Start typing a country name…"));
      if (!country_names.isEmpty ())
        {
          auto * completer = new QCompleter {country_names, edits[i]};
          completer->setCaseSensitivity (Qt::CaseInsensitive);
          completer->setFilterMode (Qt::MatchContains);
          edits[i]->setCompleter (completer);
        }
      hides[i] = new QCheckBox {tr ("Hide"), &dialog};
      hides[i]->setChecked (builtins_.enabled (QStringLiteral ("HideTerritory%1").arg (n)));
      marks[i] = new QCheckBox {tr ("Mark callsign"), &dialog};
      marks[i]->setChecked (builtins_.enabled (QStringLiteral ("HighlightTerritory%1").arg (n)));
      bool const was_empty = edits[i]->text ().trimmed ().isEmpty ();
      connect (edits[i], &QLineEdit::textEdited, &dialog, [hide = hides[i], mark = marks[i], was_empty, &auto_enabled, i] (QString const& t) {
        if (t.trimmed ().isEmpty ())
          {
            hide->setChecked (false);
            mark->setChecked (false);
          }
        else if (was_empty && !auto_enabled[i] && !hide->isChecked () && !mark->isChecked ())
          {
            auto_enabled[i] = true;
            hide->setChecked (true);
          }
      });
      grid->addWidget (edits[i], i, 1);
      grid->addWidget (hides[i], i, 2);
      grid->addWidget (marks[i], i, 3);
    }
  layout->addLayout (grid);

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  connect (buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget (buttons);

  if (dialog.exec () != QDialog::Accepted) return;
  for (int i = 0; i < 4; ++i)
    {
      int const n = i + 1;
      auto name = edits[i]->text ().trimmed ();
      if (!name.isEmpty ())
        {
          auto const exact = std::find_if (country_names.cbegin (), country_names.cend (), [&name] (QString const& item) {
            return item.compare (name, Qt::CaseInsensitive) == 0;
          });
          if (exact != country_names.cend ()) name = *exact;
        }
      builtins_.options.insert (QStringLiteral ("Territory%1").arg (n), name);
      builtins_.options.insert (QStringLiteral ("HideTerritory%1").arg (n), !name.isEmpty () && hides[i]->isChecked ());
      builtins_.options.insert (QStringLiteral ("HighlightTerritory%1").arg (n), !name.isEmpty () && marks[i]->isChecked ());
    }
  sync_ui_from_builtins ();
}

void SimpleDecodeSettingsWidget::edit_hidden_stations ()
{
  HiddenStationsDialog dialog {builtins_.hidden_stations, show_paused_migration_notice_, false, this, is_known_prefix_};
  if (dialog.exec () != QDialog::Accepted) return;
  builtins_.hidden_stations = dialog.entries ();
  update_summaries ();
}

#include "moc_SimpleDecodeSettingsWidget.cpp"
