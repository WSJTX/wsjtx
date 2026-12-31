#ifndef DECODE_RULES_DIALOG_HPP_
#define DECODE_RULES_DIALOG_HPP_

#include <QDialog>
#include <QFont>
#include <QHash>
#include <QWidget>

#include "DecodeRuleSettings.hpp"

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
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
  void focus_initial_control ();

Q_SIGNALS:
  void validity_changed (bool valid);
  void preview_toggled (bool visible);

private:
  using Path = QList<int>;

  void resizeEvent (QResizeEvent *) override;
  int selected_rule () const;
  int adjacent_rule (int direction) const;
  DecodeRules::PolicyRule& rule ();
  DecodeRules::Expression& expression (Path const&);
  void create_rule_with_template (DecodeRules::PolicyActionKind kind);
  void rebuild_list (QString const& selected_id);
  void load_rule ();
  void update_rule ();
  void update_rule_actions ();
  void update_preview ();
  void build_conditions ();
  void build_actions ();
  bool matches_search (DecodeRules::PolicyRule const&, QString const& query) const;
  void populate_rule_item (QListWidgetItem *, int index) const;
  void on_item_changed (QListWidgetItem *);
  void reorder_item (QString const& source_id, int target_index);
  void edit_watchlists ();
  void edit_subdivision_mappings ();
  void add_expression (Path const&, DecodeRules::Expression::Kind);
  void remove_expression (Path);
  QWidget * condition_editor (Path const&, QWidget * parent);

  QList<DecodeRules::PolicyRule> rules_;
  QList<DecodeRules::EditorSample> samples_;
  DecodeRules::BuiltinRuleSettings builtins_;
  std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&,
                                                 DecodeRules::EditorSample const&)> builtin_preview_;
  bool audio_enabled_;
  QFont decode_font_;
  QString validation_error_;
  QListWidget * list_;
  QLineEdit * search_;
  QToolButton * new_rule_;
  QPushButton * up_;
  QPushButton * down_;
  QPushButton * remove_;
  QPushButton * manage_;
  QWidget * detail_;
  QLabel * empty_state_;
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
