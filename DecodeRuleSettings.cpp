#include "DecodeRuleSettings.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QObject>
#include <QSettings>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace
{
  using namespace DecodeRules;

  constexpr int minimum_format_version = 1;
  constexpr int format_version = 2;
  constexpr int maximum_document_bytes = 2 * 1024 * 1024;
  constexpr int maximum_expression_depth = 32;

  template<typename Enum>
  using Name = std::pair<Enum, char const *>;

  template<typename Enum, std::size_t size>
  QString name (Name<Enum> const (&entries)[size], Enum value)
  {
    for (auto const& entry : entries)
      if (entry.first == value) return QString::fromLatin1 (entry.second);
    return {};
  }

  template<typename Enum, std::size_t size>
  Enum value (Name<Enum> const (&entries)[size], QJsonValue const& json, Enum fallback)
  {
    auto const name = json.toString ();
    for (auto const& entry : entries)
      if (name == QLatin1String {entry.second}) return entry.first;
    return fallback;
  }

  constexpr Name<Field> fields[] {
    {Field::Message, "message"}, {Field::FullCallsign, "callsign"},
    {Field::ReportedGrid, "reported-grid"}, {Field::DXCCPrefix, "dxcc-prefix"},
    {Field::Continent, "continent"}, {Field::Band, "band"}, {Field::Mode, "mode"},
    {Field::SNR, "snr"}, {Field::History, "worked-history"},
  };
  constexpr Name<Operator> operators[] {
    {Operator::Contains, "contains"}, {Operator::ContainsToken, "contains-token"},
    {Operator::Regex, "regex"}, {Operator::EqualsAny, "equals-any"},
    {Operator::StartsWith, "starts-with"}, {Operator::GridWithin, "grid-within"},
    {Operator::Range, "range"},
  };
  constexpr Name<Expression::Kind> kinds[] {
    {Expression::Kind::Predicate, "predicate"}, {Expression::Kind::All, "all"},
    {Expression::Kind::Any, "any"}, {Expression::Kind::Not, "not"},
  };
  constexpr Name<HistoryQuery::Dimension> history_dimensions[] {
    {HistoryQuery::Dimension::Callsign, "callsign"}, {HistoryQuery::Dimension::DXCC, "dxcc"},
    {HistoryQuery::Dimension::Grid, "grid"},
  };
  constexpr Name<ScopeSelector::Kind> history_scopes[] {
    {ScopeSelector::Kind::Any, "any"}, {ScopeSelector::Kind::CurrentReception, "receive"},
    {ScopeSelector::Kind::Specific, "specific"},
  };
  constexpr Name<TimeSelector::Kind> history_times[] {
    {TimeSelector::Kind::AllTime, "all-time"}, {TimeSelector::Kind::TodayUTC, "today-utc"},
  };

  QJsonObject encode_condition (Condition const& condition)
  {
    QJsonObject result {
      {QStringLiteral ("field"), name (fields, condition.field_)},
      {QStringLiteral ("operator"), name (operators, condition.operator_)},
      {QStringLiteral ("values"), QJsonArray::fromStringList (condition.values_)},
    };
    if (condition.has_minimum_) result.insert (QStringLiteral ("minimum"), condition.minimum_);
    if (condition.has_maximum_) result.insert (QStringLiteral ("maximum"), condition.maximum_);
    if (condition.field_ == Field::History)
      {
        auto const& history = condition.history_;
        QJsonObject encoded_history {
          {QStringLiteral ("dimension"), name (history_dimensions, history.dimension_)},
          {QStringLiteral ("band"), name (history_scopes, history.band_selector_.kind_)},
          {QStringLiteral ("mode"), name (history_scopes, history.mode_selector_.kind_)},
          {QStringLiteral ("time"), name (history_times, history.time_.kind_)},
          {QStringLiteral ("gridPrecision"), history.grid_precision_},
        };
        if (history.band_selector_.kind_ == ScopeSelector::Kind::Specific)
          encoded_history.insert (QStringLiteral ("bandValue"), history.band_selector_.value_);
        result.insert (QStringLiteral ("history"), encoded_history);
      }
    return result;
  }

  Condition decode_condition (QJsonObject const& json)
  {
    Condition result;
    result.field_ = value (fields, json.value (QStringLiteral ("field")), Field::Message);
    result.operator_ = value (operators, json.value (QStringLiteral ("operator")), Operator::ContainsToken);
    for (auto const& value : json.value (QStringLiteral ("values")).toArray ()) result.values_ << value.toString ();
    auto const minimum = json.value (QStringLiteral ("minimum"));
    auto const maximum = json.value (QStringLiteral ("maximum"));
    result.has_minimum_ = minimum.isDouble ();
    result.minimum_ = minimum.toDouble ();
    result.has_maximum_ = maximum.isDouble ();
    result.maximum_ = maximum.toDouble ();
    if (result.field_ == Field::History)
      {
        auto const history = json.value (QStringLiteral ("history")).toObject ();
        result.history_.dimension_ = value (history_dimensions, history.value (QStringLiteral ("dimension")), HistoryQuery::Dimension::Callsign);
        result.history_.band_selector_.kind_ = value (history_scopes, history.value (QStringLiteral ("band")), ScopeSelector::Kind::Any);
        result.history_.band_selector_.value_ = history.value (QStringLiteral ("bandValue")).toString ();
        result.history_.mode_selector_.kind_ = value (history_scopes, history.value (QStringLiteral ("mode")), ScopeSelector::Kind::Any);
        result.history_.time_.kind_ = value (history_times, history.value (QStringLiteral ("time")), TimeSelector::Kind::AllTime);
        result.history_.grid_precision_ = history.value (QStringLiteral ("gridPrecision")).toInt ();
      }
    return result;
  }

  QJsonObject encode_expression (Expression const& expression)
  {
    auto const key = name (kinds, expression.kind_);
    if (expression.kind_ == Expression::Kind::Predicate)
      return {{key, encode_condition (expression.condition_)}};
    QJsonArray children;
    for (auto const& child : expression.children_) children.append (encode_expression (child));
    return {{key, children}};
  }

  Expression decode_expression (QJsonObject const& json, int depth = 1)
  {
    if (depth > maximum_expression_depth || json.size () != 1) return {};
    Expression result;
    auto const item = json.constBegin ();
    result.kind_ = value (kinds, item.key (), Expression::Kind::Unset);
    if (result.kind_ == Expression::Kind::Predicate) result.condition_ = decode_condition (item.value ().toObject ());
    else
      for (auto const& child : item.value ().toArray ())
        result.children_ << decode_expression (child.toObject (), depth + 1);
    return result;
  }

  bool uses_v2_action (PolicyAction const& action)
  {
    return action.kind_ == PolicyActionKind::Foreground
      || (action.kind_ == PolicyActionKind::Background && action.target_ != QLatin1String {"sender"});
  }

  int required_format_version (QList<PolicyRule> const& rules)
  {
    for (auto const& rule : rules)
      for (auto const& action : rule.actions_)
        if (uses_v2_action (action)) return 2;
    return 1;
  }

  QString encoded_action_kind (PolicyAction const& action, int version)
  {
    switch (action.kind_)
      {
      case PolicyActionKind::Background:
        if (action.target_ == QLatin1String {"sender"}) return QStringLiteral ("highlight-sender");
        if (version >= 2 && action.target_ == QLatin1String {"row"}) return QStringLiteral ("highlight-row");
        return {};
      case PolicyActionKind::Foreground:
        if (version < 2) return {};
        if (action.target_ == QLatin1String {"sender"}) return QStringLiteral ("highlight-sender-foreground");
        if (action.target_ == QLatin1String {"row"}) return QStringLiteral ("highlight-row-foreground");
        return {};
      case PolicyActionKind::Notify: return QStringLiteral ("play-alert");
      case PolicyActionKind::SuppressVisibility: return QStringLiteral ("hide");
      case PolicyActionKind::AllowVisibility: return QStringLiteral ("show");
      default: return {};
      }
  }

  QJsonObject encode_action (PolicyAction const& action, int version)
  {
    QJsonObject result {
      {QStringLiteral ("id"), action.id_},
      {QStringLiteral ("kind"), encoded_action_kind (action, version)},
    };
    if (action.kind_ == PolicyActionKind::Background || action.kind_ == PolicyActionKind::Foreground)
      result.insert (QStringLiteral ("color"), action.color_.name (QColor::HexArgb));
    if (action.kind_ == PolicyActionKind::Notify) result.insert (QStringLiteral ("sound"), action.target_);
    return result;
  }

  PolicyAction decode_action (QJsonObject const& json, int version)
  {
    PolicyAction result;
    result.id_ = json.value (QStringLiteral ("id")).toString ();
    auto const kind = json.value (QStringLiteral ("kind")).toString ();
    if (kind == QLatin1String {"highlight-sender"})
      {
        result.kind_ = PolicyActionKind::Background;
        result.target_ = QStringLiteral ("sender");
        result.color_ = QColor {json.value (QStringLiteral ("color")).toString ()};
      }
    else if (version >= 2 && kind == QLatin1String {"highlight-row"})
      {
        result.kind_ = PolicyActionKind::Background;
        result.target_ = QStringLiteral ("row");
        result.color_ = QColor {json.value (QStringLiteral ("color")).toString ()};
      }
    else if (version >= 2 && kind == QLatin1String {"highlight-sender-foreground"})
      {
        result.kind_ = PolicyActionKind::Foreground;
        result.target_ = QStringLiteral ("sender");
        result.color_ = QColor {json.value (QStringLiteral ("color")).toString ()};
      }
    else if (version >= 2 && kind == QLatin1String {"highlight-row-foreground"})
      {
        result.kind_ = PolicyActionKind::Foreground;
        result.target_ = QStringLiteral ("row");
        result.color_ = QColor {json.value (QStringLiteral ("color")).toString ()};
      }
    else if (kind == QLatin1String {"play-alert"})
      {
        result.kind_ = PolicyActionKind::Notify;
        result.target_ = json.value (QStringLiteral ("sound")).toString ();
      }
    else if (kind == QLatin1String {"hide"})
      {
        result.kind_ = PolicyActionKind::SuppressVisibility;
        result.target_ = QStringLiteral ("band-activity");
      }
    else if (kind == QLatin1String {"show"})
      {
        result.kind_ = PolicyActionKind::AllowVisibility;
        result.target_ = QStringLiteral ("band-activity");
      }
    else result.kind_ = PolicyActionKind::AllowReporting;
    return result;
  }

  QJsonObject encode_rule (PolicyRule const& rule, int version)
  {
    QJsonArray actions;
    for (auto const& action : rule.actions_) actions.append (encode_action (action, version));
    return {
      {QStringLiteral ("id"), rule.definition_.id_},
      {QStringLiteral ("name"), rule.definition_.name_},
      {QStringLiteral ("enabled"), rule.definition_.enabled_},
      {QStringLiteral ("caseSensitive"), rule.definition_.case_sensitive_},
      {QStringLiteral ("when"), encode_expression (rule.definition_.expression_)},
      {QStringLiteral ("actions"), actions},
    };
  }

  PolicyRule decode_rule (QJsonObject const& json, int version)
  {
    PolicyRule result;
    auto& definition = result.definition_;
    definition.name_ = json.value (QStringLiteral ("name")).toString ();
    definition.id_ = json.value (QStringLiteral ("id")).toString ();
    definition.enabled_ = json.value (QStringLiteral ("enabled")).toBool ();
    definition.case_sensitive_ = json.value (QStringLiteral ("caseSensitive")).toBool ();
    definition.mode_ = PatternMode::Structured;
    definition.expression_ = decode_expression (json.value (QStringLiteral ("when")).toObject ());
    for (auto const& value : json.value (QStringLiteral ("actions")).toArray ())
      result.actions_ << decode_action (value.toObject (), version);
    return result;
  }

  bool can_edit (Condition const& condition)
  {
    auto const& values = condition.values_;
    auto const operation = condition.operator_;
    if (condition.field_ != Field::SNR && (condition.has_minimum_ || condition.has_maximum_)) return false;
    if (condition.field_ == Field::Message)
      return values.size () == 1 && (operation == Operator::Contains
        || operation == Operator::ContainsToken || operation == Operator::Regex);
    if (condition.field_ == Field::History)
      return operation == Operator::EqualsAny && values.size () == 1
        && (values.first () == QLatin1String {"true"} || values.first () == QLatin1String {"false"})
        && (condition.history_.dimension_ == HistoryQuery::Dimension::Grid || condition.history_.grid_precision_ == 4);
    if (condition.field_ == Field::SNR)
      {
        auto const representable = [] (double bound) {
          return bound >= -120. && bound <= 120. && std::round (bound * 100.) / 100. == bound;
        };
        return operation == Operator::Range && values.isEmpty ()
          && (!condition.has_minimum_ || representable (condition.minimum_))
          && (!condition.has_maximum_ || representable (condition.maximum_));
      }
    if (values.isEmpty () || std::any_of (values.cbegin (), values.cend (), [&] (QString const& entry) {
      return entry != entry.trimmed () || entry.contains (QLatin1Char (','))
        || (condition.field_ == Field::Band && entry.contains (QLatin1Char (' ')));
    })) return false;
    switch (condition.field_)
      {
      case Field::FullCallsign: return operation == Operator::EqualsAny || operation == Operator::StartsWith;
      case Field::ReportedGrid: return operation == Operator::GridWithin;
      case Field::DXCCPrefix:
      case Field::Continent:
      case Field::Band:
      case Field::Mode: return operation == Operator::EqualsAny;
      default: return false;
      }
  }

  bool can_edit (Expression const& expression)
  {
    return expression.kind_ == Expression::Kind::Predicate ? can_edit (expression.condition_)
      : std::all_of (expression.children_.cbegin (), expression.children_.cend (),
                     [] (Expression const& child) {return can_edit (child);});
  }

  RuleSettings invalid_settings (QStringList errors = {})
  {
    RuleSettings result;
    result.status = RuleSettingsStatus::Invalid;
    result.errors = std::move (errors);
    return result;
  }

  constexpr char old_profile_key[] {"Configuration/DecodeRules"};
  constexpr char unified_profile_key[] {"Configuration/UnifiedDecodeRules"};
  constexpr char colors_key[] {"Configuration/DecodeHighlighting"};
  constexpr int unified_profile_version {1};

  struct LegacySwitch
  {
    char const * key;
    bool default_enabled {false};
  };

  constexpr LegacySwitch configuration_switches[] {
    {"Blacklisted"}, {"Whitelisted"}, {"AlwaysPass"}, {"FiltersForWaitAndPounceOnly"}, {"FiltersForWord2"}, {"TwoDays"},
    {"HighlightOrange"}, {"HighlightBlue"}, {"highlight_DXcall", true}, {"highlight_DXgrid", true},
    {"alert_CQ"}, {"alert_MyCall"}, {"alert_DXCC"}, {"alert_DXCCOB"}, {"alert_Grid"}, {"alert_GridOB"},
    {"alert_Continent"}, {"alert_ContinentOB"}, {"alert_CQZ"}, {"alert_CQZOB"}, {"alert_ITUZ"}, {"alert_ITUZOB"},
    {"alert_DXcall"}, {"alert_QSYmessage"},
  };

  constexpr char const * common_switches[] {
    "HighlightB4", "HighlightToday", "HighlightIgnored", "HideB4", "HideToday", "HideIgnored",
    "IgnoreB4", "IgnoreToday", "IgnoreIgnored", "HideTerritory1", "HideTerritory2", "HideTerritory3", "HideTerritory4",
    "HighlightTerritory1", "HighlightTerritory2", "HighlightTerritory3", "HighlightTerritory4",
    "HideEU", "HideNA", "HideSA", "HideAS", "HideAF", "HideOC", "HideAN", "HighlightWhitelistEntries",
  };

  QVariantMap legacy_builtin_options (QSettings const * root)
  {
    auto value = [root] (QString const& key, QVariant const& fallback) {
      return root ? root->value (key, fallback) : fallback;
    };
    auto const configuration = QStringLiteral ("Configuration/");
    auto const common = QStringLiteral ("Common/");
    QVariantMap result;
    for (auto const& entry : configuration_switches)
      {
        auto const key = QString::fromLatin1 (entry.key);
        result.insert (key, value (configuration + key, entry.default_enabled).toBool ());
      }
    for (auto entry : common_switches)
      {
        auto const key = QString::fromLatin1 (entry);
        result.insert (key, value (common + key, false).toBool ());
      }
    auto const wanted = value (configuration + QStringLiteral ("alert_Wanted"), false).toBool ();
    result.insert (QStringLiteral ("WantedOrange"), wanted && result.value (QStringLiteral ("HighlightOrange")).toBool ());
    result.insert (QStringLiteral ("WantedBlue"), wanted && result.value (QStringLiteral ("HighlightBlue")).toBool ());
    result.insert (QStringLiteral ("WantedWhitelist"), wanted && result.value (QStringLiteral ("HighlightWhitelistEntries")).toBool ());

    for (auto const& key : {"Territory1", "Territory2", "Territory3", "Territory4", "HighlightOrangeCallsigns", "HighlightBlueCallsigns"})
      result.insert (key, value (configuration + QLatin1String {key}, QString {}).toString ());
    for (auto const& prefix : {"Blacklist", "Whitelist", "Pass"})
      {
        QStringList entries;
        for (int index = 1; index <= 12; ++index)
          entries << value (configuration + QLatin1String {prefix} + QString::number (index), QString {}).toString ();
        result.insert (prefix, entries);
      }
    return result;
  }

  bool valid_builtin_rules (BuiltinRuleSettings const& rules)
  {
    static auto const expected = legacy_builtin_options (nullptr);
    if (rules.options.size () != expected.size ()) return false;
    for (auto entry = expected.cbegin (); entry != expected.cend (); ++entry)
      if (rules.options.value (entry.key ()).userType () != entry.value ().userType ()) return false;

    using Highlight = DecodeHighlightingModel::Highlight;
    auto const types = QMetaEnum::fromType<Highlight> ();
    return std::all_of (rules.colors.cbegin (), rules.colors.cend (), [&types] (auto const& item) {
      return types.valueToKey (static_cast<int> (item.type_));
    });
  }

  DecodeRuleProfile legacy_profile (QSettings const& root)
  {
    DecodeRuleProfile result;
    auto const stored_colors = root.value (colors_key);
    auto colors = stored_colors.value<DecodeHighlightingModel::HighlightItems> ();
    if (colors.isEmpty ()) colors = DecodeHighlightingModel::default_items ();
    result.builtins = {legacy_builtin_options (&root), std::move (colors)};
    if (root.contains (old_profile_key))
      result.custom = decode_rule_settings (root.value (old_profile_key).toByteArray ());
    result.status = result.custom.status;
    if (result.status == RuleSettingsStatus::Valid
        && ((root.contains (colors_key) && stored_colors.userType () != qMetaTypeId<DecodeHighlightingModel::HighlightItems> ())
            || !valid_builtin_rules (result.builtins)))
      result.status = RuleSettingsStatus::Invalid;
    return result;
  }

  DecodeRuleProfile decode_profile (QVariant const& value)
  {
    DecodeRuleProfile result;
    result.status = RuleSettingsStatus::Invalid;
    if (value.userType () != QMetaType::QVariantMap) return result;
    auto const document = value.toMap ();
    auto const version = document.value (QStringLiteral ("version"));
    if (version.userType () != QMetaType::Int) return result;
    if (version.toInt () > unified_profile_version)
      {
        result.status = RuleSettingsStatus::UnsupportedVersion;
        return result;
      }

    auto const custom = document.value (QStringLiteral ("custom"));
    auto const options = document.value (QStringLiteral ("options"));
    auto const colors = document.value (QStringLiteral ("colors"));
    using Colors = DecodeHighlightingModel::HighlightItems;
    if (version.toInt () != unified_profile_version || document.size () != 4
        || custom.userType () != QMetaType::QByteArray || options.userType () != QMetaType::QVariantMap
        || colors.userType () != qMetaTypeId<Colors> ()) return result;

    result.builtins = {options.toMap (), colors.value<Colors> ()};
    if (!valid_builtin_rules (result.builtins)) return result;
    result.custom = decode_rule_settings (custom.toByteArray ());
    result.status = result.custom.status;
    return result;
  }

  bool write_profile (QSettings& root, QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    auto const previous = root.value (unified_profile_key);
    root.setValue (unified_profile_key, QVariantMap {
      {QStringLiteral ("version"), unified_profile_version},
      {QStringLiteral ("custom"), encode_rule_settings (rules)},
      {QStringLiteral ("options"), builtins.options},
      {QStringLiteral ("colors"), QVariant::fromValue (builtins.colors)},
    });
    root.sync ();
    if (root.status () == QSettings::NoError) return true;
    if (previous.isValid ()) root.setValue (unified_profile_key, previous);
    else root.remove (unified_profile_key);
    return false;
  }
}

namespace DecodeRules
{
  RuleSettings compile_rule_settings (QList<PolicyRule> rules)
  {
    auto policy = std::make_unique<PolicySet> (rules);
    if (!policy->valid ()) return invalid_settings (policy->errors ());

    auto const version = required_format_version (rules);
    for (auto const& rule : rules)
      {
        if (rule.definition_.name_.trimmed ().isEmpty ())
          return invalid_settings ({QObject::tr ("Enter a name for every decode rule.")});
        for (auto const& action : rule.actions_)
          if (action.kind_ == PolicyActionKind::Notify && action.target_ != QLatin1String {"Wanted"}
              && action.target_ != QLatin1String {"DXcall"})
            return invalid_settings ({QObject::tr ("Choose a supported alert sound for %1.").arg (rule.definition_.name_)});
        auto const& expression = rule.definition_.expression_;
        if (rule.definition_.name_.size () > 128 || (expression.kind_ != Expression::Kind::All && expression.kind_ != Expression::Kind::Any)
            || !can_edit (expression) || !(decode_rule (encode_rule (rule, version), version) == rule))
          return invalid_settings ({QObject::tr ("The saved rule format does not support part of %1.").arg (rule.definition_.name_)});
      }

    if (encode_rule_settings (rules).size () > maximum_document_bytes)
      return invalid_settings ({QObject::tr ("The decode rule list is too large to save.")});

    RuleSettings result;
    result.filters_enabled = std::any_of (rules.cbegin (), rules.cend (), [] (PolicyRule const& rule) {
      return rule.definition_.enabled_ && std::any_of (rule.actions_.cbegin (), rule.actions_.cend (), [] (PolicyAction const& action) {
        return action.kind_ == PolicyActionKind::SuppressVisibility;
      });
    });
    if (std::any_of (rules.cbegin (), rules.cend (), [] (PolicyRule const& rule) {return rule.definition_.enabled_;}))
      result.policy = std::move (policy);
    result.rules = std::move (rules);
    return result;
  }

  QByteArray encode_rule_settings (QList<PolicyRule> const& rules)
  {
    auto const version = required_format_version (rules);
    QJsonArray items;
    for (auto const& rule : rules) items.append (encode_rule (rule, version));
    return QJsonDocument {QJsonObject {
      {QStringLiteral ("version"), version},
      {QStringLiteral ("rules"), items},
    }}.toJson (QJsonDocument::Compact);
  }

  RuleSettings decode_rule_settings (QByteArray const& bytes)
  {
    if (bytes.size () > maximum_document_bytes) return invalid_settings ();
    auto const document = QJsonDocument::fromJson (bytes);
    auto const object = document.object ();
    auto const version = object.value (QStringLiteral ("version")).toInt ();
    if (version > format_version)
      {
        RuleSettings result;
        result.status = RuleSettingsStatus::UnsupportedVersion;
        return result;
      }
    auto const items = object.value (QStringLiteral ("rules"));
    if (version < minimum_format_version || !items.isArray () || object.size () != 2) return invalid_settings ();
    auto const json_rules = items.toArray ();
    if (json_rules.size () > PolicySet::maximum_rules) return invalid_settings ();

    QList<PolicyRule> rules;
    rules.reserve (json_rules.size ());
    for (auto const& value : json_rules)
      {
        auto const json = value.toObject ();
        if (!value.isObject () || json.value (QStringLiteral ("actions")).toArray ().size () > PolicySet::maximum_actions_per_rule)
          return invalid_settings ();
        auto rule = decode_rule (json, version);
        // Reject unrecognized or mistyped data before it can be replaced by an edited copy.
        if (encode_rule (rule, version) != json) return invalid_settings ();
        rules << std::move (rule);
      }
    return compile_rule_settings (std::move (rules));
  }

  bool BuiltinRuleSettings::enabled (QString const& key) const {return options.value (key).toBool ();}
  QStringList BuiltinRuleSettings::entries (QString const& key) const {return options.value (key).toStringList ();}
  QString BuiltinRuleSettings::text (QString const& key) const {return options.value (key).toString ();}

  bool operator == (BuiltinRuleSettings const& lhs, BuiltinRuleSettings const& rhs)
  {
    return lhs.options == rhs.options && lhs.colors == rhs.colors;
  }

  bool operator != (BuiltinRuleSettings const& lhs, BuiltinRuleSettings const& rhs) {return !(lhs == rhs);}

  DecodeRuleProfile load_decode_rule_profile (QSettings& source)
  {
    // QSettings retains its first error. Isolate migration so later attempts can succeed.
    QSettings root {source.fileName (), source.format ()};
    root.beginGroup (source.group ());
    root.sync ();
    bool const malformed = source.status () == QSettings::FormatError || root.status () == QSettings::FormatError;
    if (root.contains (unified_profile_key))
      {
        auto saved = decode_profile (root.value (unified_profile_key));
        if (!malformed && saved.status == RuleSettingsStatus::Valid && root.status () == QSettings::NoError) return saved;
        auto fallback = legacy_profile (root);
        fallback.status = saved.status == RuleSettingsStatus::UnsupportedVersion
          ? RuleSettingsStatus::UnsupportedVersion : RuleSettingsStatus::Invalid;
        return fallback;
      }

    auto result = legacy_profile (root);
    if (result.status != RuleSettingsStatus::Valid) return result;
    if (malformed)
      result.status = RuleSettingsStatus::Invalid;
    else if (root.status () != QSettings::NoError || !write_profile (root, result.custom.rules, result.builtins))
      result.status = RuleSettingsStatus::MigrationPending;
    return result;
  }

  std::optional<DecodeRuleProfile> recover_decode_rule_profile (QSettings& source)
  {
    if (source.status () == QSettings::FormatError) return std::nullopt;
    QSettings root {source.fileName (), source.format ()};
    root.beginGroup (source.group ());
    root.sync ();
    if (root.status () != QSettings::NoError) return std::nullopt;

    auto recovered = legacy_profile (root);
    bool const has_unified = root.contains (unified_profile_key);
    auto const saved = root.value (unified_profile_key);
    auto const status = has_unified ? decode_profile (saved).status : recovered.status;
    if (status != RuleSettingsStatus::Invalid) return std::nullopt;

    if (!valid_builtin_rules (recovered.builtins))
      recovered.builtins.colors = DecodeHighlightingModel::default_items ();
    if (recovered.custom.status != RuleSettingsStatus::Valid) recovered.custom = {};

    if (has_unified)
      {
        auto const backup = QStringLiteral ("Configuration/DecodeRulesRecoveryBackups/%1")
          .arg (QUuid::createUuid ().toString (QUuid::WithoutBraces));
        root.setValue (backup, saved);
        root.sync ();
        if (root.status () != QSettings::NoError || !root.contains (backup)) return std::nullopt;
      }
    if (!write_profile (root, recovered.custom.rules, recovered.builtins)) return std::nullopt;
    recovered.status = RuleSettingsStatus::Valid;
    return recovered;
  }

  bool save_decode_rule_profile (QSettings& root, QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    if (!valid_builtin_rules (builtins) || compile_rule_settings (rules).status != RuleSettingsStatus::Valid) return false;
    if (root.status () == QSettings::FormatError) return false;
    QSettings writer {root.fileName (), root.format ()};
    writer.beginGroup (root.group ());
    writer.sync ();
    if (writer.status () != QSettings::NoError
        || decode_profile (writer.value (unified_profile_key)).status != RuleSettingsStatus::Valid) return false;
    return write_profile (writer, rules, builtins);
  }
}
