#ifndef DECODE_RULES_DIALOG_HPP_
#define DECODE_RULES_DIALOG_HPP_

#include <QDialog>
#include <QFont>
#include <QHash>
#include <QWidget>

#include "DecodeRuleSettings.hpp"

class QAction;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class QTextBrowser;
class QToolButton;

class DecodeRulesEditorWidget final : public QWidget
{
  Q_OBJECT

public:
  DecodeRulesEditorWidget (QList<DecodeRules::PolicyRule> rules, QList<DecodeRules::EditorSample> samples,
                           QWidget * parent = nullptr, DecodeRules::BuiltinRuleSettings builtins = {},
                           std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                                          DecodeRules::EditorSample const&)> builtin_preview = {},
                           bool audio_enabled = true, QFont decode_font = {});

  QList<DecodeRules::PolicyRule> effective_rules () const;
  DecodeRules::BuiltinRuleSettings const& builtins () const { return builtins_; }
  QString validation_error () const { return validation_error_; }
  bool is_valid () const { return validation_error_.isEmpty (); }

  void reset (QList<DecodeRules::PolicyRule> rules, DecodeRules::BuiltinRuleSettings builtins,
              std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                             DecodeRules::EditorSample const&)> builtin_preview,
              bool audio_enabled, QFont decode_font);
  void set_samples (QList<DecodeRules::EditorSample> samples);
  void release_samples ();
  void set_builtin_preview (std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                                           DecodeRules::EditorSample const&)> builtin_preview);
  void set_audio_enabled (bool enabled);
  void set_preview_visible (bool visible);
  void set_decode_font (QFont const& decode_font);
  void refresh_theme ();
  void select_filters_view ();
  void focus_initial_control ();

Q_SIGNALS:
  void validity_changed (bool valid);
  void preview_toggled (bool visible);

private:
  using Path = QList<int>;
  struct BuiltinToggle;
  struct BuiltinItem;
  struct InvalidWantedDraft
  {
    QStringList calls, prefixes, exclusions;
    QString error;
  };
  struct RememberedBuiltin
  {
    bool highlight_color {false};
    QStringList toggles;
  };

  void resizeEvent (QResizeEvent *) override;
  int current_view () const;
  void set_current_view (int view, bool emit_refresh = true);
  int selected_rule () const;
  int adjacent_rule (int direction) const;
  int selected_builtin () const;
  DecodeRules::PolicyRule& rule ();
  DecodeRules::Expression& expression (Path const&);
  void rebuild_list (QString const& selected_id);
  void load_rule ();
  void update_rule ();
  void update_rule_actions ();
  void update_preview ();
  void build_conditions ();
  void build_actions ();
  QList<BuiltinItem> builtin_items () const;
  QString builtin_item_title (BuiltinItem const&) const;
  QString builtin_item_text (BuiltinItem const&) const;
  bool builtin_is_active (BuiltinItem const&) const;
  bool matches_search (DecodeRules::PolicyRule const&, QString const& query) const;
  bool matches_search (BuiltinItem const&, QString const& query) const;
  void populate_rule_item (QListWidgetItem *, int index) const;
  void populate_builtin_item (QListWidgetItem *, int index, BuiltinItem const&) const;
  void on_item_changed (QListWidgetItem *);
  void reorder_item (QString const& source_id, int target_index, bool is_custom);
  void build_builtin (BuiltinItem const&);
  void update_builtin ();
  void edit_watchlists ();
  void edit_subdivision_mappings ();
  void setup_color_presets (QMenu *);
  void update_color_presets_menu ();
  void add_expression (Path const&, DecodeRules::Expression::Kind);
  void remove_expression (Path);
  QWidget * condition_editor (Path const&, QWidget * parent);

  QList<DecodeRules::PolicyRule> rules_;
  QList<DecodeRules::EditorSample> samples_;
  DecodeRules::BuiltinRuleSettings builtins_;
  QHash<QString, RememberedBuiltin> remembered_builtins_;
  QHash<QString, InvalidWantedDraft> invalid_wanted_drafts_;
  std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                 DecodeRules::EditorSample const&)> builtin_preview_;
  bool audio_enabled_;
  QFont decode_font_;
  QString validation_error_;
  QListWidget * list_;
  QButtonGroup * view_;
  QLineEdit * search_;
  QPushButton * new_rule_;
  QPushButton * up_;
  QPushButton * down_;
  QPushButton * remove_;
  QToolButton * manage_;
  QAction * presets_separator_;
  QMenu * presets_menu_;
  QWidget * detail_;
  QWidget * builtin_detail_;
  QLineEdit * name_;
  QCheckBox * enabled_;
  QComboBox * logic_;
  QWidget * conditions_;
  QWidget * actions_;
  QPushButton * add_action_;
  QLabel * custom_color_note_;
  QLabel * visibility_scope_;
  QComboBox * sample_;
  QCheckBox * show_hidden_colors_;
  QToolButton * preview_toggle_;
  bool preview_chosen_ {false};
  QTextBrowser * preview_;
  QLabel * validation_;
};

class DecodeRulesDialog final : public QDialog
{
  Q_OBJECT

public:
  DecodeRulesDialog (QList<DecodeRules::PolicyRule> rules, QList<DecodeRules::EditorSample> samples,
                     QWidget * parent = nullptr, DecodeRules::BuiltinRuleSettings builtins = {},
                     std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                                    DecodeRules::EditorSample const&)> builtin_preview = {},
                     bool audio_enabled = true, QFont decode_font = {});
  QList<DecodeRules::PolicyRule> const& rules () const { return accepted_rules_; }
  DecodeRules::BuiltinRuleSettings const& builtins () const { return editor_->builtins (); }
  void prepare_direct_apply ();
  DecodeRulesEditorWidget& editor () const { return *editor_; }
  void accept () override;

private:
  DecodeRulesEditorWidget * editor_;
  QPushButton * ok_;
  QList<DecodeRules::PolicyRule> accepted_rules_;
};

#endif
