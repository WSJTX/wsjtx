#ifndef DECODE_RULE_SETTINGS_HPP_
#define DECODE_RULE_SETTINGS_HPP_

#include "DecodeRuleActions.hpp"
#include "models/DecodeHighlightingModel.hpp"

#include <QByteArray>
#include <QSet>
#include <QStringView>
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
  constexpr int maximum_hidden_stations {4096};
  bool is_valid_hidden_station_callsign (QString const& normalized);
  QString legacy_switch_settings_key (QString const& key);
  void copy_settings_codec (QSettings const& source, QSettings& target);

  struct HiddenStationEntry final
  {
    QString callsign_;
    bool include_portable_ {false};
    bool enabled_ {true};
    bool skip_only_ {false};
    QString portable_base_ {};

    bool matches (QStringView sender) const;
  };

  bool operator == (HiddenStationEntry const&, HiddenStationEntry const&);
  bool operator != (HiddenStationEntry const&, HiddenStationEntry const&);

  struct BuiltinRuleSettings final
  {
    QVariantMap options;
    DecodeHighlightingModel::HighlightItems colors;
    QList<Watchlist> watchlists {};
    QList<SubdivisionMapping> subdivisions {};
    QList<HiddenStationEntry> hidden_stations {};

    bool enabled (QString const& key) const;
    QStringList entries (QString const& key) const;
    QString text (QString const& key) const;
    bool matches_hidden_station (QStringView sender, HiddenStationEntry * matched = nullptr) const;
    bool skips_station (QStringView sender, bool legacy_wait_reply_match = false) const;
    int active_hidden_station_count () const;
    int active_skip_only_station_count () const;
    int paused_hidden_station_count () const;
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
    int imported_paused_ignore_entries {0};
  };

  DecodeRuleProfile load_decode_rule_profile (QSettings& root, QString const& legacy_ignore_list_path = {});
  std::optional<DecodeRuleProfile> recover_decode_rule_profile (QSettings& root, QString const& legacy_ignore_list_path = {});
  QVariantMap decode_rule_profile_update (QSettings const&, QList<PolicyRule> const&, BuiltinRuleSettings const&);
  bool save_decode_rule_profile (QSettings& root, QList<PolicyRule> const&, BuiltinRuleSettings const&);
}

#endif
