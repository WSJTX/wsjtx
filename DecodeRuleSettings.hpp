#ifndef DECODE_RULE_SETTINGS_HPP_
#define DECODE_RULE_SETTINGS_HPP_

#include "DecodeRuleActions.hpp"
#include "models/DecodeHighlightingModel.hpp"

#include <QByteArray>
#include <QSet>
#include <QVariant>
#include <memory>
#include <optional>

class QSettings;

namespace DecodeRules
{
  enum class RuleSettingsStatus { Valid, Invalid, UnsupportedVersion, MigrationPending };

  struct RuleSettings final
  {
    RuleSettingsStatus status {RuleSettingsStatus::Valid};
    QList<PolicyRule> rules;
    std::unique_ptr<PolicySet> policy;
    bool filters_enabled {false};
    QStringList errors;
  };

  RuleSettings compile_rule_settings (QList<PolicyRule>);
  QByteArray encode_rule_settings (QList<PolicyRule> const&);
  RuleSettings decode_rule_settings (QByteArray const&);

  QString builtin_alert_key (DecodeHighlightingModel::Highlight type);

  struct BuiltinRuleSettings final
  {
    QVariantMap options;
    DecodeHighlightingModel::HighlightItems colors;
    QList<Watchlist> watchlists {};
    QList<SubdivisionMapping> subdivisions {};

    bool enabled (QString const& key) const;
    QStringList entries (QString const& key) const;
    QString text (QString const& key) const;
  };

  bool operator == (BuiltinRuleSettings const&, BuiltinRuleSettings const&);
  bool operator != (BuiltinRuleSettings const&, BuiltinRuleSettings const&);
  QSet<QString> referenced_watchlists (PolicyRule const&);
  QString watchlist_reference_error (QList<PolicyRule> const&, BuiltinRuleSettings const&);

  struct BuiltinRulePreview final
  {
    struct Span
    {
      int start;
      int length;
      Theme::TextStyle style;
      QString source;
    };

    QStringList details;
    QString display_line;
    int payload_start {0};
    int payload_end {0};
    bool hides_band_activity {false};
    bool filters_automatic_selection {false};
    bool bypass {false};
    bool suppresses_custom_alert {false};
    bool other_band_activity_suppression {false};
    bool keeps_caller_visible {false};
    DecodeHighlightingModel::ResolvedHighlight row_highlight {DecodeHighlightingModel::Highlight::CQ, {}, {}};
    QList<Span> spans;
    QString immediate_alert;
    QStringList queued_alerts;
    std::function<QString (EditorRuleEffects const&, DecodeContext const&)> custom_alert_preview {};
  };

  struct DecodeRuleProfile final
  {
    RuleSettings custom;
    BuiltinRuleSettings builtins;
    RuleSettingsStatus status {RuleSettingsStatus::Valid};
  };

  DecodeRuleProfile load_decode_rule_profile (QSettings& root);
  std::optional<DecodeRuleProfile> recover_decode_rule_profile (QSettings& root);
  bool save_decode_rule_profile (QSettings& root, QList<PolicyRule> const&, BuiltinRuleSettings const&);
}

#endif
