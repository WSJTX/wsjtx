#include "DecodeRuleSettings.hpp"
#include "Radio.hpp"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QObject>
#include <QRegularExpression>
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
  constexpr int format_version = 4;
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
    {Field::CallingCQ, "calling-cq"}, {Field::DirectedCQ, "directed-cq"},
    {Field::AddressedToMe, "addressed-to-me"}, {Field::FinishingQso, "finishing-qso"},
    {Field::AudioFrequency, "audio-frequency"}, {Field::AbsoluteDT, "absolute-dt"},
    {Field::Distance, "distance"}, {Field::Bearing, "bearing"}, {Field::Subdivision, "subdivision"},
    {Field::Watchlist, "watchlist"}, {Field::LoTWListed, "lotw-listed"}, {Field::LoTWUploadAge, "lotw-upload-age"},

  };
  constexpr Name<Operator> operators[] {
    {Operator::Contains, "contains"}, {Operator::ContainsToken, "contains-token"},
    {Operator::Regex, "regex"}, {Operator::EqualsAny, "equals-any"},
    {Operator::StartsWith, "starts-with"}, {Operator::GridWithin, "grid-within"},
    {Operator::Range, "range"}, {Operator::IsPresent, "is-present"}, {Operator::IsMissing, "is-missing"},
  };
  constexpr Name<Expression::Kind> kinds[] {
    {Expression::Kind::Predicate, "predicate"}, {Expression::Kind::All, "all"},
    {Expression::Kind::Any, "any"}, {Expression::Kind::Not, "not"},
  };
  constexpr Name<HistoryQuery::Dimension> history_dimensions[] {
    {HistoryQuery::Dimension::Callsign, "callsign"}, {HistoryQuery::Dimension::DXCC, "dxcc"},
    {HistoryQuery::Dimension::Grid, "grid"}, {HistoryQuery::Dimension::Subdivision, "subdivision"},
  };
  constexpr Name<ScopeSelector::Kind> history_scopes[] {
    {ScopeSelector::Kind::Any, "any"}, {ScopeSelector::Kind::CurrentReception, "receive"},
    {ScopeSelector::Kind::Specific, "specific"},
  };
  constexpr Name<TimeSelector::Kind> history_times[] {
    {TimeSelector::Kind::AllTime, "all-time"}, {TimeSelector::Kind::TodayUTC, "today-utc"},
  };

  constexpr Name<HistoryQuery::Criterion> history_criteria[] {
    {HistoryQuery::Criterion::Confirmed, "lotw-confirmed"},
    {HistoryQuery::Criterion::WorkedUnconfirmed, "lotw-worked-unconfirmed"},
  };
  constexpr Name<AlertGroup> alert_groups[] {
    {AlertGroup::Sender, "sender"}, {AlertGroup::Grid, "grid"}, {AlertGroup::DXCC, "dxcc"},
  };
  ConfirmationPolicy const lotw_only {QStringLiteral ("lotw-only"), {QStringLiteral ("LoTW")}};

  QJsonObject encode_condition (Condition const& condition)
  {
    QJsonObject result {
      {QStringLiteral ("field"), name (fields, condition.field_)},
      {QStringLiteral ("operator"), name (operators, condition.operator_)},
      {QStringLiteral ("values"), QJsonArray::fromStringList (condition.values_)},
    };
    if (condition.has_minimum_) result.insert (QStringLiteral ("minimum"), condition.minimum_);
    if (condition.has_maximum_) result.insert (QStringLiteral ("maximum"), condition.maximum_);
    if (condition.maximum_age_seconds_ != -1)
      result.insert (QStringLiteral ("recentGridSeconds"), condition.maximum_age_seconds_);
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
        if (history.criterion_ != HistoryQuery::Criterion::Worked)
          encoded_history.insert (QStringLiteral ("criterion"), name (history_criteria, history.criterion_));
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
    result.maximum_age_seconds_ = json.value (QStringLiteral ("recentGridSeconds")).toInt (-1);
    if (result.field_ == Field::History)
      {
        auto const history = json.value (QStringLiteral ("history")).toObject ();
        result.history_.dimension_ = value (history_dimensions, history.value (QStringLiteral ("dimension")), HistoryQuery::Dimension::Callsign);
        result.history_.band_selector_.kind_ = value (history_scopes, history.value (QStringLiteral ("band")), ScopeSelector::Kind::Any);
        result.history_.band_selector_.value_ = history.value (QStringLiteral ("bandValue")).toString ();
        result.history_.mode_selector_.kind_ = value (history_scopes, history.value (QStringLiteral ("mode")), ScopeSelector::Kind::Any);
        result.history_.time_.kind_ = value (history_times, history.value (QStringLiteral ("time")), TimeSelector::Kind::AllTime);
        result.history_.grid_precision_ = history.value (QStringLiteral ("gridPrecision")).toInt ();
        result.history_.criterion_ = value (history_criteria, history.value (QStringLiteral ("criterion")), HistoryQuery::Criterion::Worked);
        if (result.history_.criterion_ != HistoryQuery::Criterion::Worked) result.history_.confirmation_policy_ = lotw_only;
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

  bool uses_v3_condition (Expression const& expression)
  {
    if (expression.kind_ != Expression::Kind::Predicate)
      return std::any_of (expression.children_.cbegin (), expression.children_.cend (), uses_v3_condition);
    auto const& condition = expression.condition_;
    switch (condition.field_)
      {
      case Field::FullCallsign:
        return condition.operator_ != Operator::EqualsAny && condition.operator_ != Operator::StartsWith;
      case Field::ReportedGrid:
        return condition.operator_ != Operator::GridWithin;
      case Field::History:
        return condition.history_.criterion_ != HistoryQuery::Criterion::Worked
          || condition.history_.dimension_ == HistoryQuery::Dimension::Subdivision;
      case Field::Message: case Field::DXCCPrefix: case Field::Continent:
      case Field::Band: case Field::Mode: case Field::SNR:
        return false;
      default:
        return true;
      }
  }

  int required_format_version (QList<PolicyRule> const& rules)
  {
    int version = minimum_format_version;
    for (auto const& rule : rules)
      {
        if (uses_v3_condition (rule.definition_.expression_)) version = 3;
        for (auto const& action : rule.actions_)
          {
            if (action.kind_ == PolicyActionKind::MarkWanted) return 4;
            if (action.cooldown_seconds_) version = 3;
            if (uses_v2_action (action)) version = std::max (version, 2);
          }
      }
    return version;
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
      case PolicyActionKind::MarkWanted: return QStringLiteral ("mark-wanted");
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
    if (action.kind_ == PolicyActionKind::Notify)
      {
        result.insert (QStringLiteral ("sound"), action.target_);
        if (version >= 3 && action.cooldown_seconds_)
          {
            result.insert (QStringLiteral ("cooldownSeconds"), action.cooldown_seconds_);
            result.insert (QStringLiteral ("cooldownGroup"), name (alert_groups, action.cooldown_group_));
          }
      }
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
        if (version >= 3)
          {
            result.cooldown_seconds_ = json.value (QStringLiteral ("cooldownSeconds")).toInt ();
            result.cooldown_group_ = value (alert_groups, json.value (QStringLiteral ("cooldownGroup")), AlertGroup::Sender);
          }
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
    else if (version >= 4 && kind == QLatin1String {"mark-wanted"})
      {
        result.kind_ = PolicyActionKind::MarkWanted;
        result.target_ = QStringLiteral ("call-roster");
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
    auto const numeric = is_numeric_field (condition.field_);
    if (!numeric && (condition.has_minimum_ || condition.has_maximum_)) return false;
    if (condition.maximum_age_seconds_ != -1 && condition.field_ != Field::Distance && condition.field_ != Field::Bearing) return false;
    if (condition.field_ == Field::ReportedGrid && (operation == Operator::IsPresent || operation == Operator::IsMissing))
      return values.isEmpty ();
    if (condition.field_ == Field::FullCallsign && operation == Operator::Regex)
      return values.size () == 1;
    if (condition.field_ == Field::Message)
      return values.size () == 1 && (operation == Operator::Contains
        || operation == Operator::ContainsToken || operation == Operator::Regex);
    if (condition.field_ == Field::History)
      return operation == Operator::EqualsAny && values.size () == 1
        && (values.first () == QLatin1String {"true"} || values.first () == QLatin1String {"false"})
        && (condition.history_.dimension_ == HistoryQuery::Dimension::Grid || condition.history_.grid_precision_ == 4)
        && (condition.history_.criterion_ == HistoryQuery::Criterion::Worked
            || condition.history_.confirmation_policy_ == lotw_only);
    if (numeric)
      {
        double minimum = 0., maximum = 0., scale = 100.;
        switch (condition.field_)
          {
          case Field::SNR: minimum = -120.; maximum = 120.; break;
          case Field::AudioFrequency: maximum = 100000.; scale = 1.; break;
          case Field::AbsoluteDT: maximum = 120.; scale = 1000.; break;
          case Field::Distance: maximum = 20100.; break;
          case Field::Bearing: maximum = 360.; break;
          case Field::LoTWUploadAge: maximum = 36500.; scale = 1.; break;
          default: return false;
          }
        auto const representable = [=] (double bound) {
          return bound >= minimum && bound <= maximum && std::round (bound * scale) / scale == bound;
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
      case Field::FullCallsign: return operation == Operator::EqualsAny || operation == Operator::StartsWith || operation == Operator::Contains;
      case Field::ReportedGrid: return operation == Operator::GridWithin;
      case Field::DXCCPrefix:
      case Field::Continent:
      case Field::Band:
      case Field::Mode: case Field::DirectedCQ: case Field::Subdivision: return operation == Operator::EqualsAny;
      case Field::Watchlist: return operation == Operator::EqualsAny && values.size () == 1;
      case Field::CallingCQ: case Field::AddressedToMe: case Field::FinishingQso: case Field::LoTWListed:
        return operation == Operator::EqualsAny && values.size () == 1
          && (values.first () == QLatin1String {"true"} || values.first () == QLatin1String {"false"});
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
  constexpr int unified_profile_version {3};
  constexpr char keep_callers_key[] {"KeepCallersVisible"};
  constexpr char show_hidden_callers_key[] {"ShowHiddenCallers"};
  constexpr char hidden_stations_key[] {"hiddenStations"};
  constexpr int maximum_hidden_station_bytes {640 * 1024};
  constexpr int hidden_stations_member_bytes {sizeof (",\"hiddenStations\":") - 1};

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
    result.insert (QLatin1String {keep_callers_key}, false);
    result.insert (QLatin1String {show_hidden_callers_key}, false);
    return result;
  }

  QJsonObject encode_resources (BuiltinRuleSettings const& rules, int version = unified_profile_version)
  {
    QJsonArray watchlists;
    for (auto const& watchlist : rules.watchlists)
      {
        QJsonArray senders, band_slots;
        for (auto const& sender : watchlist.senders_)
          senders << QJsonObject {{QStringLiteral ("operation"), name (operators, sender.operation ())},
                                  {QStringLiteral ("pattern"), sender.value ()}};
        for (auto const& slot : watchlist.slots_)
          band_slots << QJsonObject {{QStringLiteral ("dxccPrefix"), slot.dxcc_prefix_}, {QStringLiteral ("band"), slot.band_}};
        QJsonObject item {{QStringLiteral ("id"), watchlist.id_}, {QStringLiteral ("name"), watchlist.name_},
                          {QStringLiteral ("senders"), senders}, {QStringLiteral ("slots"), band_slots}};
        if (watchlist.starts_.isValid ()) item.insert (QStringLiteral ("startUtc"), watchlist.starts_.toUTC ().toString (Qt::ISODateWithMs));
        if (watchlist.ends_.isValid ()) item.insert (QStringLiteral ("endUtc"), watchlist.ends_.toUTC ().toString (Qt::ISODateWithMs));
        watchlists << item;
      }
    QJsonArray subdivisions;
    for (auto const& mapping : rules.subdivisions)
      subdivisions << QJsonObject {
        {QStringLiteral ("call"), mapping.callsign_},
        {QStringLiteral ("dxcc"), mapping.subdivision_.adif_dxcc_},
        {QStringLiteral ("code"), mapping.subdivision_.code_},
        {QStringLiteral ("expiresUtc"), mapping.expires_.toUTC ().toString (Qt::ISODateWithMs)},
      };
    QJsonObject result {{QStringLiteral ("watchlists"), watchlists}, {QStringLiteral ("subdivisions"), subdivisions}};
    if (version >= 3)
      {
        QJsonArray hidden;
        for (auto const& entry : rules.hidden_stations)
          {
            QJsonObject item {
              {QStringLiteral ("call"), entry.callsign_},
              {QStringLiteral ("portable"), entry.include_portable_},
              {QStringLiteral ("enabled"), entry.enabled_},
            };
            if (entry.skip_only_) item.insert (QStringLiteral ("skipOnly"), true);
            if (!entry.portable_base_.isEmpty ()) item.insert (QStringLiteral ("portableBase"), entry.portable_base_);
            hidden << item;
          }
        result.insert (QLatin1String {hidden_stations_key}, hidden);
      }
    return result;
  }

  bool resource_components_fit (QJsonObject resources, int version)
  {
    if (version >= 3)
      {
        auto const hidden = resources.take (QLatin1String {hidden_stations_key});
        if (!hidden.isArray ()
            || QJsonDocument {hidden.toArray ()}.toJson (QJsonDocument::Compact).size () > maximum_hidden_station_bytes)
          return false;
      }
    return QJsonDocument {resources}.toJson (QJsonDocument::Compact).size () <= maximum_document_bytes;
  }

  bool decode_resources (QByteArray const& bytes, BuiltinRuleSettings& rules, int version)
  {
    auto const max_bytes = maximum_document_bytes + (version >= 3 ? maximum_hidden_station_bytes + hidden_stations_member_bytes : 0);
    if (bytes.size () > max_bytes) return false;
    auto const resources = QJsonDocument::fromJson (bytes).object ();
    if (!resource_components_fit (resources, version)) return false;
    for (auto const& list : resources.value (QStringLiteral ("watchlists")).toArray ())
      {
        auto const item = list.toObject ();
        Watchlist watchlist;
        watchlist.id_ = item.value (QStringLiteral ("id")).toString ();
        watchlist.name_ = item.value (QStringLiteral ("name")).toString ();
        watchlist.starts_ = QDateTime::fromString (item.value (QStringLiteral ("startUtc")).toString (), Qt::ISODateWithMs);
        watchlist.ends_ = QDateTime::fromString (item.value (QStringLiteral ("endUtc")).toString (), Qt::ISODateWithMs);
        for (auto const& entry : item.value (QStringLiteral ("senders")).toArray ())
          {
            auto const sender = entry.toObject ();
            watchlist.senders_ << SenderPattern {value (operators, sender.value (QStringLiteral ("operation")), Operator::IsMissing),
                                                sender.value (QStringLiteral ("pattern")).toString ()};
          }
        for (auto const& entry : item.value (QStringLiteral ("slots")).toArray ())
          {
            auto const slot = entry.toObject ();
            watchlist.slots_ << BandSlot {slot.value (QStringLiteral ("dxccPrefix")).toString (), slot.value (QStringLiteral ("band")).toString ()};
          }
        rules.watchlists << std::move (watchlist);
      }
    for (auto const& entry : resources.value (QStringLiteral ("subdivisions")).toArray ())
      {
        auto const item = entry.toObject ();
        rules.subdivisions << SubdivisionMapping {
          item.value (QStringLiteral ("call")).toString (),
          {item.value (QStringLiteral ("dxcc")).toInt (), item.value (QStringLiteral ("code")).toString ()},
          QDateTime::fromString (item.value (QStringLiteral ("expiresUtc")).toString (), Qt::ISODateWithMs),
        };
      }
    if (version >= 3)
      {
        for (auto const& entry : resources.value (QLatin1String {hidden_stations_key}).toArray ())
          {
            auto const item = entry.toObject ();
            rules.hidden_stations << HiddenStationEntry {
              item.value (QStringLiteral ("call")).toString (),
              item.value (QStringLiteral ("portable")).toBool (),
              item.value (QStringLiteral ("enabled")).toBool (),
              item.value (QStringLiteral ("skipOnly")).toBool (),
              item.value (QStringLiteral ("portableBase")).toString (),
            };
          }
      }
    return resources == encode_resources (rules, version);
  }

  bool valid_profile_resources (BuiltinRuleSettings const& rules)
  {
    if (rules.watchlists.size () > 128 || rules.subdivisions.size () > 4096
        || rules.hidden_stations.size () > maximum_hidden_stations) return false;
    static QRegularExpression const identifier {QStringLiteral (R"(\A[A-Za-z0-9_-]+\z)")};
    static QRegularExpression const call_pattern {QStringLiteral (R"(\A[A-Z0-9/]+\z)"), QRegularExpression::CaseInsensitiveOption};
    static QRegularExpression const adif_band {QStringLiteral (R"(\A[0-9]+(?:\.[0-9]+)?(?:m|cm|mm)\z)"), QRegularExpression::CaseInsensitiveOption};
    QSet<QString> ids, names;
    for (auto const& watchlist : rules.watchlists)
      {
        auto const title = watchlist.name_.trimmed ().toCaseFolded ();
        if (watchlist.id_.size () > 128 || !identifier.match (watchlist.id_).hasMatch () || ids.contains (watchlist.id_)
            || title.isEmpty () || watchlist.name_.size () > 128 || names.contains (title)
            || (watchlist.starts_.isValid () && watchlist.ends_.isValid () && watchlist.starts_ >= watchlist.ends_)
            || watchlist.senders_.size () + watchlist.slots_.size () > 4096) return false;
        ids.insert (watchlist.id_);
        names.insert (title);
        for (auto const& sender : watchlist.senders_)
          if (!sender.valid ()) return false;
        for (auto const& slot : watchlist.slots_)
          if (slot.dxcc_prefix_.size () > 32 || !call_pattern.match (slot.dxcc_prefix_).hasMatch ()
              || !adif_band.match (slot.band_).hasMatch ()) return false;
      }
    for (auto const& mapping : rules.subdivisions)
      if (!Radio::is_callsign (mapping.callsign_) || !mapping.subdivision_.valid () || !mapping.expires_.isValid ()) return false;
    QSet<QString> hidden_calls;
    for (auto const& entry : rules.hidden_stations)
      {
        if (!is_valid_hidden_station_callsign (entry.callsign_)
            || hidden_calls.contains (entry.callsign_))
          return false;
        hidden_calls.insert (entry.callsign_);
        if (!entry.portable_base_.isEmpty ()
            && (entry.portable_base_.contains (QLatin1Char ('/'))
                || !is_valid_hidden_station_callsign (entry.portable_base_)
                || !Radio::callsign_matches_station (entry.callsign_, entry.portable_base_, true))) return false;
      }
    return true;
  }

  bool valid_builtin_rules (BuiltinRuleSettings const& rules)
  {
    static auto const expected = legacy_builtin_options (nullptr);
    if (rules.options.size () != expected.size ()) return false;
    for (auto entry = expected.cbegin (); entry != expected.cend (); ++entry)
      if (rules.options.value (entry.key ()).userType () != entry.value ().userType ()) return false;

    using Highlight = DecodeHighlightingModel::Highlight;
    auto const types = QMetaEnum::fromType<Highlight> ();
    return valid_profile_resources (rules) && std::all_of (rules.colors.cbegin (), rules.colors.cend (), [&types] (auto const& item) {
      return types.valueToKey (static_cast<int> (item.type_));
    });
  }

  bool populate_legacy_hidden_stations (DecodeRuleProfile& profile, QString const& path)
  {
    if (path.isEmpty ()) return true;

    QFileInfo const info {path};
    if (!info.exists () && !info.isSymLink ()) return true;
    if (!info.isFile ()) return false;

    QFile file {path};
    if (!file.open (QIODevice::ReadOnly | QIODevice::Text)) return false;
    auto const text = QString::fromUtf8 (file.readAll ());
    if (file.error () != QFileDevice::NoError) return false;

    bool const hide = profile.builtins.enabled (QStringLiteral ("HideIgnored"));
    bool const skip_only = !hide && profile.builtins.enabled (QStringLiteral ("IgnoreIgnored"));
    bool const enabled = hide || skip_only;
    static QRegularExpression const separator {QStringLiteral (R"([,\r\n]+)")};
    QSet<QString> seen;
    QList<HiddenStationEntry> imported;
    for (auto const& raw : text.split (separator, Qt::SkipEmptyParts))
      {
        auto const call = Radio::normalize_callsign (raw);
        if (seen.contains (call) || !is_valid_hidden_station_callsign (call))
          continue;
        if (imported.size () >= maximum_hidden_stations) return false;
        seen.insert (call);
        imported << HiddenStationEntry {call, false, enabled, skip_only};
      }
    profile.builtins.hidden_stations = std::move (imported);
    if (!enabled) profile.imported_paused_ignore_entries = profile.builtins.hidden_stations.size ();
    return true;
  }

  bool has_legacy_profile_settings (QSettings const& root)
  {
    auto const groups = root.childGroups ();
    return groups.contains (QStringLiteral ("Configuration"))
      || groups.contains (QStringLiteral ("Common"));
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

  DecodeRuleProfile decode_profile (QVariant const& value, int * decoded_version = nullptr)
  {
    DecodeRuleProfile result;
    result.status = RuleSettingsStatus::Invalid;
    if (value.userType () != QMetaType::QVariantMap) return result;
    auto const document = value.toMap ();
    auto const version = document.value (QStringLiteral ("version"));
    if (version.userType () != QMetaType::Int) return result;
    int const doc_version = version.toInt ();
    if (decoded_version) *decoded_version = doc_version;
    if (doc_version > unified_profile_version)
      {
        result.status = RuleSettingsStatus::UnsupportedVersion;
        return result;
      }

    auto const custom = document.value (QStringLiteral ("custom"));
    auto const options = document.value (QStringLiteral ("options"));
    auto const colors = document.value (QStringLiteral ("colors"));
    if (custom.userType () != QMetaType::QByteArray) return result;
    result.custom = decode_rule_settings (custom.toByteArray ());
    if (result.custom.status == RuleSettingsStatus::UnsupportedVersion)
      {
        result.status = result.custom.status;
        return result;
      }

    using Colors = DecodeHighlightingModel::HighlightItems;
    bool const v1 = doc_version == 1;
    bool const v2 = doc_version == 2;
    if ((!v1 && !v2 && doc_version != unified_profile_version) || document.size () != (v1 ? 4 : 5)
        || options.userType () != QMetaType::QVariantMap || colors.userType () != qMetaTypeId<Colors> ()) return result;

    result.builtins = {options.toMap (), colors.value<Colors> ()};
    if (v1)
      {
        if (result.builtins.options.contains (QLatin1String {keep_callers_key})
            || result.builtins.options.contains (QLatin1String {show_hidden_callers_key}))
          return result;
        result.builtins.options.insert (QLatin1String {keep_callers_key}, false);
        result.builtins.options.insert (QLatin1String {show_hidden_callers_key}, false);
      }
    else
      {
        if (v2)
          {
            if (result.builtins.options.contains (QLatin1String {show_hidden_callers_key})) return result;
            result.builtins.options.insert (QLatin1String {show_hidden_callers_key}, false);
          }
        auto const resources = document.value (QStringLiteral ("resources"));
        if (resources.userType () != QMetaType::QByteArray
            || !decode_resources (resources.toByteArray (), result.builtins, doc_version))
          return result;
      }
    if (!valid_builtin_rules (result.builtins)) return result;
    result.status = result.custom.status;
    return result;
  }

  QVariantMap profile_document (QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    if (!valid_builtin_rules (builtins)) return {};
    auto const resources = encode_resources (builtins);
    if (!resource_components_fit (resources, unified_profile_version)) return {};
    return {
      {QStringLiteral ("version"), unified_profile_version},
      {QStringLiteral ("custom"), encode_rule_settings (rules)},
      {QStringLiteral ("options"), builtins.options},
      {QStringLiteral ("colors"), QVariant::fromValue (builtins.colors)},
      {QStringLiteral ("resources"), QJsonDocument {resources}.toJson (QJsonDocument::Compact)},
    };
  }

  bool write_profile (QSettings& root, QVariant const& document)
  {
    auto const previous = root.value (unified_profile_key);
    root.setValue (unified_profile_key, document);
    root.sync ();
    if (root.status () == QSettings::NoError) return true;
    if (previous.isValid ()) root.setValue (unified_profile_key, previous);
    else root.remove (unified_profile_key);
    return false;
  }

  bool migrate_profile (QSettings& root, DecodeRuleProfile& profile, QString const& legacy_ignore_list_path)
  {
    if (!populate_legacy_hidden_stations (profile, legacy_ignore_list_path) || root.status () != QSettings::NoError)
      return false;
    auto const document = profile_document (profile.custom.rules, profile.builtins);
    return !document.isEmpty () && write_profile (root, document);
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
        if (required_format_version ({rule}) > version || encode_rule (rule, version) != json) return invalid_settings ();
        rules << std::move (rule);
      }
    return compile_rule_settings (std::move (rules));
  }

  QString builtin_alert_key (DecodeHighlightingModel::Highlight type)
  {
    using Highlight = DecodeHighlightingModel::Highlight;
    switch (type)
      {
      case Highlight::CQ: return QStringLiteral ("alert_CQ");
      case Highlight::MyCall: return QStringLiteral ("alert_MyCall");
      case Highlight::DXCC: return QStringLiteral ("alert_DXCC");
      case Highlight::DXCCBand: return QStringLiteral ("alert_DXCCOB");
      case Highlight::Grid: return QStringLiteral ("alert_Grid");
      case Highlight::GridBand: return QStringLiteral ("alert_GridOB");
      case Highlight::Continent: return QStringLiteral ("alert_Continent");
      case Highlight::ContinentBand: return QStringLiteral ("alert_ContinentOB");
      case Highlight::CQZone: return QStringLiteral ("alert_CQZ");
      case Highlight::CQZoneBand: return QStringLiteral ("alert_CQZOB");
      case Highlight::ITUZone: return QStringLiteral ("alert_ITUZ");
      case Highlight::ITUZoneBand: return QStringLiteral ("alert_ITUZOB");
      case Highlight::Tx:
      case Highlight::Call:
      case Highlight::CallBand:
      case Highlight::LotW: return {};
      }
    return {};
  }


  bool is_valid_hidden_station_callsign (QString const& normalized)
  {
    static QRegularExpression const call_pattern {QStringLiteral (R"(\A[A-Z0-9/]+\z)")};
    return !normalized.isEmpty () && normalized.size () <= 32
      && normalized == Radio::normalize_callsign (normalized)
      && call_pattern.match (normalized).hasMatch ()
      && Radio::is_callsign (normalized);
  }

  QString legacy_switch_settings_key (QString const& key)
  {
    for (auto const& entry : configuration_switches)
      if (key == QLatin1String {entry.key}) return QStringLiteral ("Configuration/") + key;
    for (auto entry : common_switches)
      if (key == QLatin1String {entry}) return QStringLiteral ("Common/") + key;
    return {};
  }

  void copy_settings_codec (QSettings const& source, QSettings& target)
  {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (auto * codec = source.iniCodec ()) target.setIniCodec (codec);
#else
    Q_UNUSED (source)
    Q_UNUSED (target)
#endif
  }

  namespace
  {
    bool matches_normalized_sender (HiddenStationEntry const& entry, QString const& normalized_sender,
                                    QStringList const& sender_parts)
    {
      auto const& raw_target = entry.include_portable_ && !entry.portable_base_.isEmpty ()
        ? entry.portable_base_ : entry.callsign_;
      auto const target = Radio::normalize_callsign (raw_target);
      if (target.isEmpty ()) return false;
      if (normalized_sender == target) return true;
      if (!entry.include_portable_) return false;
      for (auto const& part : sender_parts)
        if (part == target) return true;
      if (target.contains (QLatin1Char ('/')))
        {
          auto const target_base = Radio::suggested_portable_base (target);
          if (!target_base.isEmpty () && target_base != target)
            {
              for (auto const& part : sender_parts)
                if (part == target_base) return true;
            }
        }
      return false;
    }
  }

  bool operator == (HiddenStationEntry const& lhs, HiddenStationEntry const& rhs)
  {
    return lhs.callsign_ == rhs.callsign_ && lhs.include_portable_ == rhs.include_portable_
      && lhs.enabled_ == rhs.enabled_ && lhs.skip_only_ == rhs.skip_only_ && lhs.portable_base_ == rhs.portable_base_;
  }

  bool operator != (HiddenStationEntry const& lhs, HiddenStationEntry const& rhs) {return !(lhs == rhs);}

  bool HiddenStationEntry::matches (QStringView sender) const
  {
    auto const& target = include_portable_ && !portable_base_.isEmpty () ? portable_base_ : callsign_;
    return Radio::callsign_matches_station (sender, target, include_portable_);
  }

  bool BuiltinRuleSettings::enabled (QString const& key) const {return options.value (key).toBool ();}
  QStringList BuiltinRuleSettings::entries (QString const& key) const {return options.value (key).toStringList ();}
  QString BuiltinRuleSettings::text (QString const& key) const {return options.value (key).toString ();}

  bool BuiltinRuleSettings::matches_hidden_station (QStringView sender, HiddenStationEntry * matched) const
  {
    if (sender.isEmpty () || hidden_stations.isEmpty ()) return false;
    auto const normalized_sender = Radio::normalize_callsign (sender);
    if (normalized_sender.isEmpty ()) return false;
    QStringList sender_parts;
    bool parts_split {false};
    auto const ensure_parts = [&] () -> QStringList const& {
      if (!parts_split)
        {
          sender_parts = normalized_sender.split (QLatin1Char ('/'), Qt::SkipEmptyParts);
          parts_split = true;
        }
      return sender_parts;
    };
    auto const entry = std::find_if (hidden_stations.cbegin (), hidden_stations.cend (), [&] (auto const& item) {
      if (!item.enabled_ || item.skip_only_) return false;
      if (!item.include_portable_) return normalized_sender == Radio::normalize_callsign (item.callsign_);
      return matches_normalized_sender (item, normalized_sender, ensure_parts ());
    });
    if (entry == hidden_stations.cend ()) return false;
    if (matched) *matched = *entry;
    return true;
  }

  bool BuiltinRuleSettings::skips_station (QStringView sender, bool legacy_wait_reply_match) const
  {
    if (sender.isEmpty () || hidden_stations.isEmpty ()) return false;
    auto const normalized_sender = Radio::normalize_callsign (sender);
    if (normalized_sender.isEmpty ()) return false;
    auto const base = legacy_wait_reply_match ? Radio::base_callsign (normalized_sender) : QString {};
    bool const legacy_ignore = legacy_wait_reply_match && enabled (QStringLiteral ("IgnoreIgnored"));
    QStringList sender_parts;
    bool parts_split {false};
    auto const ensure_parts = [&] () -> QStringList const& {
      if (!parts_split)
        {
          sender_parts = normalized_sender.split (QLatin1Char ('/'), Qt::SkipEmptyParts);
          parts_split = true;
        }
      return sender_parts;
    };
    return std::any_of (hidden_stations.cbegin (), hidden_stations.cend (), [&] (auto const& entry) {
      if (!entry.enabled_) return false;
      bool const direct = entry.include_portable_
        ? matches_normalized_sender (entry, normalized_sender, ensure_parts ())
        : normalized_sender == Radio::normalize_callsign (entry.callsign_);
      return direct || ((entry.skip_only_ || legacy_ignore) && !entry.include_portable_ && !base.isEmpty ()
                        && Radio::base_callsign (entry.callsign_) == base);
    });
  }

  int BuiltinRuleSettings::active_hidden_station_count () const
  {
    return std::count_if (hidden_stations.cbegin (), hidden_stations.cend (),
                          [] (HiddenStationEntry const& entry) {return entry.enabled_ && !entry.skip_only_;});
  }

  int BuiltinRuleSettings::active_skip_only_station_count () const
  {
    return std::count_if (hidden_stations.cbegin (), hidden_stations.cend (),
                          [] (HiddenStationEntry const& entry) {return entry.enabled_ && entry.skip_only_;});
  }

  int BuiltinRuleSettings::paused_hidden_station_count () const
  {
    return std::count_if (hidden_stations.cbegin (), hidden_stations.cend (),
                          [] (HiddenStationEntry const& entry) {return !entry.enabled_;});
  }

  bool operator == (BuiltinRuleSettings const& lhs, BuiltinRuleSettings const& rhs)
  {
    return lhs.options == rhs.options && lhs.colors == rhs.colors
      && lhs.watchlists == rhs.watchlists && lhs.subdivisions == rhs.subdivisions
      && lhs.hidden_stations == rhs.hidden_stations;
  }

  bool operator != (BuiltinRuleSettings const& lhs, BuiltinRuleSettings const& rhs) {return !(lhs == rhs);}

  QSet<QString> referenced_watchlists (PolicyRule const& rule)
  {
    QSet<QString> ids;
    auto collect = [&ids] (auto const& visit, Expression const& expression) -> void {
      if (expression.kind_ == Expression::Kind::Predicate && expression.condition_.field_ == Field::Watchlist)
        for (auto const& id : expression.condition_.values_) ids.insert (id);
      for (auto const& child : expression.children_) visit (visit, child);
    };
    collect (collect, rule.definition_.expression_);
    return ids;
  }

  QString watchlist_reference_error (QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    QSet<QString> available;
    for (auto const& list : builtins.watchlists) available.insert (list.id_);
    for (auto const& rule : rules)
      if (!referenced_watchlists (rule).subtract (available).isEmpty ())
        return QObject::tr ("A watchlist used by %1 is missing. Choose another watchlist or remove the condition.")
          .arg (rule.definition_.name_);
    return {};
  }

  DecodeRuleProfile load_decode_rule_profile (QSettings& source, QString const& legacy_ignore_list_path)
  {
    // QSettings retains its first error. Isolate migration so later attempts can succeed.
    QSettings root {source.fileName (), source.format ()};
    copy_settings_codec (source, root);
    root.beginGroup (source.group ());
    root.sync ();
    bool const malformed = source.status () == QSettings::FormatError || root.status () == QSettings::FormatError;
    if (root.contains (unified_profile_key))
      {
        int doc_version {0};
        auto saved = decode_profile (root.value (unified_profile_key), &doc_version);
        if (!malformed && saved.status == RuleSettingsStatus::Valid && root.status () == QSettings::NoError)
          {
            if (doc_version < unified_profile_version && !migrate_profile (root, saved, legacy_ignore_list_path))
              saved.status = RuleSettingsStatus::MigrationPending;
            return saved;
          }
        auto fallback = legacy_profile (root);
        if (!populate_legacy_hidden_stations (fallback, legacy_ignore_list_path))
          fallback.builtins.hidden_stations.clear ();
        fallback.status = saved.status == RuleSettingsStatus::UnsupportedVersion
          ? RuleSettingsStatus::UnsupportedVersion : RuleSettingsStatus::Invalid;
        return fallback;
      }

    auto const effective_ignore_path = has_legacy_profile_settings (root) ? legacy_ignore_list_path : QString {};
    auto result = legacy_profile (root);
    if (malformed || result.status != RuleSettingsStatus::Valid)
      {
        if (!populate_legacy_hidden_stations (result, effective_ignore_path))
          result.builtins.hidden_stations.clear ();
        if (result.status == RuleSettingsStatus::Valid) result.status = RuleSettingsStatus::Invalid;
      }
    else if (!migrate_profile (root, result, effective_ignore_path))
      result.status = RuleSettingsStatus::MigrationPending;
    return result;
  }

  std::optional<DecodeRuleProfile> recover_decode_rule_profile (QSettings& source, QString const& legacy_ignore_list_path)
  {
    if (source.status () == QSettings::FormatError) return std::nullopt;
    QSettings root {source.fileName (), source.format ()};
    copy_settings_codec (source, root);
    root.beginGroup (source.group ());
    root.sync ();
    if (root.status () != QSettings::NoError) return std::nullopt;

    auto recovered = legacy_profile (root);
    bool const has_unified = root.contains (unified_profile_key);
    auto const saved = root.value (unified_profile_key);
    auto const status = has_unified ? decode_profile (saved).status : recovered.status;
    if (status != RuleSettingsStatus::Invalid || recovered.status == RuleSettingsStatus::UnsupportedVersion) return std::nullopt;

    if (!valid_builtin_rules (recovered.builtins))
      recovered.builtins.colors = DecodeHighlightingModel::default_items ();
    if (recovered.custom.status != RuleSettingsStatus::Valid) recovered.custom = {};
    auto const effective_ignore_path = (has_unified || has_legacy_profile_settings (root))
      ? legacy_ignore_list_path : QString {};
    if (!populate_legacy_hidden_stations (recovered, effective_ignore_path)) return std::nullopt;
    auto const document = profile_document (recovered.custom.rules, recovered.builtins);
    if (document.isEmpty ()) return std::nullopt;

    if (has_unified)
      {
        auto const backup = QStringLiteral ("Configuration/DecodeRulesRecoveryBackups/%1")
          .arg (QUuid::createUuid ().toString (QUuid::WithoutBraces));
        root.setValue (backup, saved);
        root.sync ();
        if (root.status () != QSettings::NoError || !root.contains (backup)) return std::nullopt;
      }
    if (!write_profile (root, document)) return std::nullopt;
    recovered.status = RuleSettingsStatus::Valid;
    return recovered;
  }

  QVariantMap decode_rule_profile_update (QSettings const& root, QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    if (root.status () != QSettings::NoError || compile_rule_settings (rules).status != RuleSettingsStatus::Valid
        || !watchlist_reference_error (rules, builtins).isEmpty ()) return {};
    int version {0};
    if (decode_profile (root.value (unified_profile_key), &version).status != RuleSettingsStatus::Valid
        || version != unified_profile_version) return {};
    auto const document = profile_document (rules, builtins);
    if (document.isEmpty ()) return {};
    return {{QString::fromLatin1 (unified_profile_key), document}};
  }

  bool save_decode_rule_profile (QSettings& root, QList<PolicyRule> const& rules, BuiltinRuleSettings const& builtins)
  {
    if (root.status () == QSettings::FormatError) return false;
    QSettings writer {root.fileName (), root.format ()};
    copy_settings_codec (root, writer);
    writer.beginGroup (root.group ());
    writer.sync ();
    auto const update = decode_rule_profile_update (writer, rules, builtins);
    return !update.isEmpty () && write_profile (writer, update.value (unified_profile_key));
  }
}
