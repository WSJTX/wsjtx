#ifndef SIMPLE_DECODE_SETTINGS_WIDGET_HPP_
#define SIMPLE_DECODE_SETTINGS_WIDGET_HPP_

#include <functional>

#include <QFont>
#include <QStringList>
#include <QWidget>

#include "DecodeRuleSettings.hpp"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;
class QTreeWidget;

class SimpleDecodeSettingsWidget final
  : public QWidget
{
  Q_OBJECT

public:
  explicit SimpleDecodeSettingsWidget (DecodeRules::BuiltinRuleSettings const& builtins,
                                       int custom_rule_count,
                                       bool audio_enabled,
                                       QFont const& decode_font,
                                       std::function<QStringList ()> country_names_provider = {},
                                       bool show_paused_migration_notice = false,
                                       bool show_settings_pointers = true,
                                       QWidget * parent = nullptr,
                                       std::function<bool (QString const&)> is_known_prefix = {});

  DecodeRules::BuiltinRuleSettings builtins () const { return builtins_; }

  void reset (DecodeRules::BuiltinRuleSettings const& builtins,
              int custom_rule_count,
              bool audio_enabled,
              QFont const& decode_font,
              bool show_paused_migration_notice = false);
  void set_custom_rule_count (int count);
  void set_audio_enabled (bool enabled);
  void set_decode_font (QFont const& font);
  void refresh_theme ();

signals:
  void openAdvancedRulesRequested ();
  void openLogbookTabRequested ();
  void openAdvancedTabRequested ();

protected:
  bool eventFilter (QObject * watched, QEvent * event) override;

private:
  void build_ui (bool show_settings_pointers);
  void sync_ui_from_builtins ();
  void rebuild_highlights_tree (int select_row = -1);
  void sync_colors_from_tree_order ();
  void move_highlight_row (int delta);
  void edit_selected_color ();
  void apply_color_preset (DecodeHighlightingModel::ColorPreset const& preset);
  void reset_colors (bool default2);
  void update_highlight_buttons ();
  void update_audio_off_banner ();
  void update_summaries ();

  void edit_wanted_list (QString const& title, QString const& text_key,
                         QString const& color_key, QString const& sound_key);
  void edit_keyword_list (QString const& title, QString const& description,
                          QString const& list_key, QString const& enable_key,
                          QString const& mark_key = {}, QString const& sound_key = {});
  void edit_countries ();
  void edit_hidden_stations ();

  DecodeRules::BuiltinRuleSettings builtins_;
  int custom_rule_count_ {0};
  bool audio_enabled_ {false};
  QFont decode_font_;
  std::function<QStringList ()> country_names_provider_;
  std::function<bool (QString const&)> is_known_prefix_;
  bool show_paused_migration_notice_ {false};
  bool syncing_ {false};

  QLabel * audio_off_banner_ {nullptr};

  // Colors & Alerts
  QTreeWidget * highlights_tree_ {nullptr};
  QPushButton * move_up_button_ {nullptr};
  QPushButton * move_down_button_ {nullptr};
  QPushButton * edit_color_button_ {nullptr};
  QPushButton * presets_button_ {nullptr};
  QPushButton * reset_colors_button_ {nullptr};

  QLabel * wanted_orange_summary_ {nullptr};
  QCheckBox * wanted_orange_color_ {nullptr};
  QCheckBox * wanted_orange_sound_ {nullptr};
  QLabel * wanted_blue_summary_ {nullptr};
  QCheckBox * wanted_blue_color_ {nullptr};
  QCheckBox * wanted_blue_sound_ {nullptr};
  QCheckBox * dx_call_highlight_ {nullptr};
  QCheckBox * dx_grid_highlight_ {nullptr};
  QCheckBox * dx_call_sound_ {nullptr};
  QCheckBox * qsy_sound_ {nullptr};

  // Filters & Hidden Stations
  QComboBox * worked_b4_combo_ {nullptr};
  QCheckBox * worked_b4_mark_ {nullptr};
  QComboBox * worked_today_combo_ {nullptr};
  QCheckBox * worked_today_mark_ {nullptr};
  QCheckBox * worked_today_yesterday_ {nullptr};

  QCheckBox * continent_checks_[7] {};
  QLabel * countries_summary_ {nullptr};
  QLabel * hidden_stations_summary_ {nullptr};

  QCheckBox * blacklist_check_ {nullptr};
  QLabel * blacklist_summary_ {nullptr};
  QCheckBox * whitelist_check_ {nullptr};
  QLabel * whitelist_summary_ {nullptr};
  QCheckBox * whitelist_mark_ {nullptr};
  QCheckBox * whitelist_sound_ {nullptr};
  QCheckBox * always_pass_check_ {nullptr};
  QLabel * always_pass_summary_ {nullptr};

  QComboBox * keyword_scope_combo_ {nullptr};
  QCheckBox * auto_calling_only_check_ {nullptr};
  QCheckBox * keep_callers_visible_check_ {nullptr};
  QCheckBox * show_hidden_callers_check_ {nullptr};

  QPushButton * advanced_rules_button_ {nullptr};
};

#endif // SIMPLE_DECODE_SETTINGS_WIDGET_HPP_
