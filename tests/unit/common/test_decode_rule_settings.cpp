#include <QtTest>

#include <QDataStream>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>

#include "DecodeRuleSettings.hpp"

using namespace DecodeRules;

class TestDecodeRuleSettings : public QObject
{
  Q_OBJECT

  using Colors = DecodeHighlightingModel::HighlightItems;

  static constexpr auto unified_key = "Configuration/UnifiedDecodeRules";
  static constexpr auto authored_key = "Configuration/DecodeRules";
  inline static bool reject_settings_writes = false;

  static QVariantMap v2_document (QVariantMap document)
  {
    document["version"] = 2;
    auto options = document["options"].toMap ();
    options.remove ("ShowHiddenCallers");
    document["options"] = options;
    auto resources = QJsonDocument::fromJson (document["resources"].toByteArray ()).object ();
    resources.remove ("hiddenStations");
    document["resources"] = QJsonDocument {resources}.toJson (QJsonDocument::Compact);
    return document;
  }

  static Expression predicate (Field field, Operator op, QStringList values)
  {
    Expression expression;
    expression.kind_ = Expression::Kind::Predicate;
    expression.condition_.field_ = field;
    expression.condition_.operator_ = op;
    expression.condition_.values_ = values;
    return expression;
  }

  static PolicyRule rule ()
  {
    auto history = predicate (Field::History, Operator::EqualsAny, {"false"});
    history.condition_.history_.dimension_ = HistoryQuery::Dimension::DXCC;
    history.condition_.history_.band_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    history.condition_.history_.mode_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    history.condition_.history_.time_.kind_ = TimeSelector::Kind::TodayUTC;
    Expression exclude_test {Expression::Kind::Not, {}, {predicate (Field::Message, Operator::Contains, {"TEST"})}};
    Expression any {Expression::Kind::Any, {}, {history, exclude_test}};
    PolicyRule result;
    result.definition_.id_ = "wanted-6m";
    result.definition_.name_ = QStringLiteral ("Wanted on 6 m");
    result.definition_.mode_ = PatternMode::Structured;
    result.definition_.case_sensitive_ = true;
    result.definition_.expression_ = {Expression::Kind::All, {}, {predicate (Field::Band, Operator::EqualsAny, {"6m"}), any}};
    result.actions_ = {
      {"color", PolicyActionKind::Background, ActionScope::Decode, "sender", QColor {"#b53cb2e7"}},
      {"sound", PolicyActionKind::Notify, ActionScope::Decode, "Wanted", {}},
      {"hide", PolicyActionKind::SuppressVisibility, ActionScope::Decode, "band-activity", {}},
    };
    return result;
  }

private Q_SLOTS:
  void initTestCase ()
  {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    qRegisterMetaTypeStreamOperators<Colors> ("HighlightItems");
#else
    qRegisterMetaType<Colors> ("HighlightItems");
#endif
  }

  void legacy_profile_migrates_saved_values_and_authored_rule_order_once ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("profile.ini");
    auto wanted = rule ();
    auto alternate = wanted;
    alternate.definition_.id_ = "alternate";
    alternate.definition_.name_ = "Alternate";
    alternate.definition_.enabled_ = false;
    auto const custom_rules = QList<PolicyRule> {wanted, alternate};
    auto const authored = encode_rule_settings (custom_rules);
    auto const defaults = DecodeHighlightingModel::default_items ();
    Colors colors {defaults.last (), defaults.first ()};
    colors[0].foreground_ = Qt::NoBrush;
    colors[1].background_ = QColor {"#a83871c8"};
    colors[1].enabled_ = false;
    QVariantMap const legacy {
      {QStringLiteral ("Configuration/Blacklist1"), QStringLiteral ("W1AW")},
      {QStringLiteral ("Configuration/Blacklist12"), QStringLiteral (" K2aBC ")},
      {QStringLiteral ("Configuration/Blacklisted"), true},
      {QStringLiteral ("Configuration/Whitelist2"), QStringLiteral ("K1, CQ")},
      {QStringLiteral ("Configuration/Pass12"), QStringLiteral ("CQ DX")},
      {QStringLiteral ("Configuration/FiltersForWord2"), true},
      {QStringLiteral ("Configuration/FiltersForWaitAndPounceOnly"), true},
      {QStringLiteral ("Configuration/Territory4"), QStringLiteral ("United States")},
      {QStringLiteral ("Configuration/HighlightOrangeCallsigns"), QStringLiteral ("W1AW !K2ABC CQ-DX")},
      {QStringLiteral ("Configuration/HighlightBlueCallsigns"), QStringLiteral ("K2* FN42")},
      {QStringLiteral ("Configuration/alert_Wanted"), true},
      {QStringLiteral ("Configuration/alert_DXCCOB"), true},
      {QStringLiteral ("Configuration/alert_Enabled"), true},
      {QStringLiteral ("Configuration/DecodeHighlighting"), QVariant::fromValue (colors)},
      {QStringLiteral ("Common/HighlightWhitelistEntries"), true},
      {QStringLiteral ("Common/HideTerritory4"), true},
      {QStringLiteral ("Common/HideAS"), true},
      {QStringLiteral ("Common/BypassFilters"), true},
      {QString::fromLatin1 (authored_key), authored},
    };
    {
      QSettings root {file, QSettings::IniFormat};
      for (auto item = legacy.cbegin (); item != legacy.cend (); ++item) root.setValue (item.key (), item.value ());
      root.sync ();
      QCOMPARE (root.status (), QSettings::NoError);
    }

    BuiltinRuleSettings edited;
    {
      QSettings root {file, QSettings::IniFormat};
      auto profile = load_decode_rule_profile (root);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QVERIFY (profile.custom.rules == custom_rules);
      QVERIFY (profile.builtins.colors == colors);
      auto const blacklist = profile.builtins.entries ("Blacklist");
      QCOMPARE (blacklist.size (), 12);
      QCOMPARE (blacklist.first (), QString {"W1AW"});
      QVERIFY (blacklist.at (1).isEmpty ());
      QCOMPARE (blacklist.last (), QString {" K2aBC "});
      QCOMPARE (profile.builtins.entries ("Whitelist").at (1), QString {"K1, CQ"});
      QCOMPARE (profile.builtins.entries ("Pass").last (), QString {"CQ DX"});
      QVERIFY (!profile.builtins.enabled ("Whitelisted"));
      QVERIFY (!profile.builtins.enabled ("AlwaysPass"));
      QVERIFY (!profile.builtins.enabled ("HighlightOrange"));
      QCOMPARE (profile.builtins.text ("HighlightOrangeCallsigns"), QString {"W1AW !K2ABC CQ-DX"});
      QCOMPARE (profile.builtins.text ("HighlightBlueCallsigns"), QString {"K2* FN42"});
      QCOMPARE (profile.builtins.text ("Territory4"), QString {"United States"});
      for (auto const& key : {"Blacklisted", "FiltersForWord2", "FiltersForWaitAndPounceOnly", "HighlightWhitelistEntries",
                              "HideTerritory4", "HideAS", "WantedWhitelist", "alert_DXCCOB"})
        QVERIFY2 (profile.builtins.enabled (key), key);
      QVERIFY (!profile.builtins.enabled ("WantedOrange"));
      QVERIFY (!profile.builtins.enabled ("WantedBlue"));
      QVERIFY (!profile.builtins.options.contains ("BypassFilters"));
      QVERIFY (!profile.builtins.options.contains ("alert_Enabled"));
      QVERIFY (root.contains (unified_key));

      edited = profile.builtins;
      edited.options[QStringLiteral ("Blacklist")] = QStringList {"K3ABC", "W4ABC"};
      edited.options[QStringLiteral ("WantedBlue")] = true;
      QVERIFY (save_decode_rule_profile (root, profile.custom.rules, edited));
      QCOMPARE (root.status (), QSettings::NoError);
    }
    {
      auto const reopened = directory.filePath ("reopened.ini");
      QVERIFY (QFile::copy (file, reopened));
      QSettings root {reopened, QSettings::IniFormat};
      for (auto item = legacy.cbegin (); item != legacy.cend (); ++item)
        {
          auto const saved = root.value (item.key ());
          if (item.value ().userType () == qMetaTypeId<Colors> ()) QVERIFY (saved.value<Colors> () == colors);
          else QCOMPARE (saved, item.value ());
        }
      auto profile = load_decode_rule_profile (root);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QVERIFY (profile.custom.rules == custom_rules);
      QVERIFY (profile.builtins == edited);
    }
  }

  void default_profile_preserves_legacy_defaults ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings root {directory.filePath ("defaults.ini"), QSettings::IniFormat};
    auto profile = load_decode_rule_profile (root);
    QCOMPARE (profile.status, RuleSettingsStatus::Valid);
    QVERIFY (profile.custom.rules.isEmpty ());
    QVERIFY (!profile.custom.policy);
    QVERIFY (profile.builtins.colors == DecodeHighlightingModel::default_items ());
    QVERIFY (profile.builtins.enabled ("highlight_DXcall"));
    QVERIFY (profile.builtins.enabled ("highlight_DXgrid"));
    QVERIFY (!profile.builtins.enabled ("Blacklisted"));
    QCOMPARE (root.allKeys (), QStringList {QString::fromLatin1 (unified_key)});
  }

  void built_in_rules_preserve_full_authored_rule_capacity ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings root {directory.filePath ("full.ini"), QSettings::IniFormat};
    QList<PolicyRule> rules;
    for (int index = 0; index < PolicySet::maximum_rules; ++index)
      {
        auto authored = rule ();
        authored.definition_.id_ = QStringLiteral ("authored-%1").arg (index);
        rules << std::move (authored);
      }
    root.setValue (authored_key, encode_rule_settings (rules));
    root.setValue ("Configuration/Blacklisted", true);
    root.setValue ("Configuration/Blacklist1", "W1AW");
    auto profile = load_decode_rule_profile (root);
    QCOMPARE (profile.status, RuleSettingsStatus::Valid);
    QVERIFY (profile.custom.rules == rules);
    QVERIFY (profile.custom.policy);
    QVERIFY (profile.builtins.enabled ("Blacklisted"));
    QVERIFY (profile.builtins.colors == DecodeHighlightingModel::default_items ());
    QVERIFY (root.contains (unified_key));
  }

  void migrationCanRetryAfterWriteFailureInSameSession ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QFile blocker {directory.filePath ("blocked")};
    QVERIFY (blocker.open (QIODevice::WriteOnly));
    blocker.close ();
    QSettings root {directory.filePath ("blocked/profile.ini"), QSettings::IniFormat};
    root.setValue ("Configuration/Blacklist1", "K1ABC");
    auto failed = load_decode_rule_profile (root);
    QCOMPARE (failed.status, RuleSettingsStatus::MigrationPending);
    QCOMPARE (failed.builtins.entries ("Blacklist").first (), QStringLiteral ("K1ABC"));
    QVERIFY (!root.contains (unified_key));
    root.sync ();
    QCOMPARE (root.status (), QSettings::AccessError);

    QVERIFY (blocker.remove ());
    QVERIFY (QDir {directory.path ()}.mkdir ("blocked"));
    auto migrated = load_decode_rule_profile (root);
    QCOMPARE (migrated.status, RuleSettingsStatus::Valid);
    QVERIFY (migrated.builtins == failed.builtins);
    QVERIFY (root.contains (unified_key));
    QVERIFY (save_decode_rule_profile (root, {rule ()}, migrated.builtins));
    QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::Valid);
    auto const copy = directory.filePath ("verified.ini");
    QVERIFY (QFile::copy (root.fileName (), copy));
    QSettings reopened {copy, QSettings::IniFormat};
    auto saved = load_decode_rule_profile (reopened);
    QVERIFY (saved.custom.rules == QList<PolicyRule> {rule ()});
    QCOMPARE (reopened.value ("Configuration/Blacklist1").toString (), QStringLiteral ("K1ABC"));
  }

  void recoveryCanRetryAfterWriteFailureInSameSession ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QFile blocker {directory.filePath ("blocked")};
    QVERIFY (blocker.open (QIODevice::WriteOnly));
    blocker.close ();
    QSettings root {directory.filePath ("blocked/profile.ini"), QSettings::IniFormat};
    root.beginGroup ("Station");
    QVariantMap const damaged {{"version", 0}};
    root.setValue (unified_key, damaged);
    root.setValue ("Configuration/Whitelist1", "K1ABC");
    QVERIFY (!recover_decode_rule_profile (root));
    QCOMPARE (root.value (unified_key).toMap (), damaged);
    root.sync ();
    QCOMPARE (root.status (), QSettings::AccessError);

    QVERIFY (blocker.remove ());
    QVERIFY (QDir {directory.path ()}.mkdir ("blocked"));
    QVERIFY (recover_decode_rule_profile (root));
    auto const copy = directory.filePath ("verified.ini");
    QVERIFY (QFile::copy (root.fileName (), copy));
    QSettings reopened {copy, QSettings::IniFormat};
    reopened.beginGroup ("Station");
    QVERIFY (reopened.contains (unified_key));
    auto const profile = load_decode_rule_profile (reopened);
    QCOMPARE (profile.status, RuleSettingsStatus::Valid);
    QCOMPARE (profile.builtins.entries ("Whitelist").first (), QStringLiteral ("K1ABC"));
    reopened.beginGroup ("Configuration/DecodeRulesRecoveryBackups");
    QCOMPARE (reopened.childKeys ().size (), 1);
    QCOMPARE (reopened.value (reopened.childKeys ().first ()).toMap (), damaged);
  }

  void invalid_existing_rules_can_be_recovered_and_migration_retried ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("recover.ini");
    for (auto const& bytes : {QByteArray {"{"}, QByteArray {R"({"version":8,"rules":[]})"}})
      {
        QSettings root {file, QSettings::IniFormat};
        root.setValue (authored_key, bytes);
        root.setValue ("Configuration/Whitelist1", "KEPT");
        auto profile = load_decode_rule_profile (root);
        QCOMPARE (profile.status, decode_rule_settings (bytes).status);
        QCOMPARE (profile.builtins.entries ("Whitelist").first (), QString {"KEPT"});
        QVERIFY (!profile.custom.policy);
        QVERIFY (!save_decode_rule_profile (root, {}, profile.builtins));
        QVERIFY (!root.contains (unified_key));
        QCOMPARE (root.value (authored_key).toByteArray (), bytes);
      }

    QSettings root {file, QSettings::IniFormat};
    root.setValue (authored_key, encode_rule_settings ({rule ()}));
    auto recovered = load_decode_rule_profile (root);
    QCOMPARE (recovered.status, RuleSettingsStatus::Valid);
    QVERIFY ((recovered.custom.rules == QList<PolicyRule> {rule ()}));
    QVERIFY (root.contains (unified_key));
  }

  void unreadable_unified_documents_keep_legacy_rules_and_data_intact ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("unreadable.ini");
    {
      QSettings root {file, QSettings::IniFormat};
      root.setValue (authored_key, encode_rule_settings ({rule ()}));
      root.setValue ("Configuration/Blacklisted", true);
      QVERIFY (load_decode_rule_profile (root).custom.policy);
      auto document = root.value (unified_key).toMap ();
      auto options = document.value ("options").toMap ();
      options[QStringLiteral ("Blacklisted")] = QStringLiteral ("false");
      document[QStringLiteral ("options")] = options;
      root.setValue (unified_key, document);
      root.sync ();
    }
    {
      QSettings root {file, QSettings::IniFormat};
      auto const malformed = root.value (unified_key).toMap ();
      auto profile = load_decode_rule_profile (root);
      QCOMPARE (profile.status, RuleSettingsStatus::Invalid);
      QVERIFY (profile.builtins.enabled ("Blacklisted"));
      QVERIFY ((profile.custom.rules == QList<PolicyRule> {rule ()}));
      QVERIFY (!save_decode_rule_profile (root, {}, profile.builtins));
      QCOMPARE (root.value (unified_key).toMap (), malformed);
      QVariantMap const future {{"version", 17}, {"extra", "keep"}};
      root.setValue (unified_key, future);
      root.sync ();
      profile = load_decode_rule_profile (root);
      QCOMPARE (profile.status, RuleSettingsStatus::UnsupportedVersion);
      QVERIFY (profile.builtins.enabled ("Blacklisted"));
      QVERIFY ((profile.custom.rules == QList<PolicyRule> {rule ()}));
      QVERIFY (!save_decode_rule_profile (root, {}, profile.builtins));
      QVERIFY (!recover_decode_rule_profile (root));
      QCOMPARE (root.value (unified_key).toMap (), future);
      root.beginGroup ("Configuration/DecodeRulesRecoveryBackups");
      QVERIFY (root.childKeys ().isEmpty ());
      root.endGroup ();

      root.setValue (unified_key, malformed);
      QVERIFY (recover_decode_rule_profile (root));
    }
    {
      QSettings root {file, QSettings::IniFormat};
      auto profile = load_decode_rule_profile (root);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QVERIFY (profile.builtins.enabled ("Blacklisted"));
      QVERIFY (profile.custom.rules == QList<PolicyRule> {rule ()});
      QCOMPARE (root.value (authored_key).toByteArray (), encode_rule_settings ({rule ()}));
      root.beginGroup ("Configuration/DecodeRulesRecoveryBackups");
      auto const backups = root.childKeys ();
      QCOMPARE (backups.size (), 1);
      QCOMPARE (root.value (backups.first ()).toMap ().value ("options").toMap ().value ("Blacklisted"),
                QVariant {QStringLiteral ("false")});
      root.endGroup ();
      QVERIFY (!recover_decode_rule_profile (root));
    }
  }

  void profile_round_trip_preserves_order_and_scoped_actions ()
  {
    auto wanted = rule ();
    auto other = wanted;
    other.definition_.id_ = "weaker";
    other.definition_.name_ = "Alternate highlight";
    auto& specific_band = other.definition_.expression_.children_[1].children_[0].condition_.history_.band_selector_;
    specific_band = {ScopeSelector::Kind::Specific, QStringLiteral ("6m")};
    other.actions_ = {{"color", PolicyActionKind::Background, ActionScope::Decode, "sender", QColor {"#ff4a2301"}}};
    auto disabled = wanted;
    disabled.definition_.id_ = "disabled";
    disabled.definition_.name_ = "Disabled filter";
    disabled.definition_.enabled_ = false;

    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("profile.ini");
    auto const key = QStringLiteral ("Configuration/DecodeRules");
    QList<PolicyRule> const input {wanted, other, disabled};
    {
      QSettings profile {file, QSettings::IniFormat};
      profile.setValue (key, encode_rule_settings (input));
      profile.sync ();
      QCOMPARE (profile.status (), QSettings::NoError);
    }
    QSettings profile {file, QSettings::IniFormat};
    auto settings = decode_rule_settings (profile.value (key).toByteArray ());
    QCOMPARE (settings.status, RuleSettingsStatus::Valid);
    QVERIFY (settings.rules == input);
    QVERIFY (settings.filters_enabled);
    QVERIFY (settings.policy);

    DecodeContext context;
    context.band_ = "6m";
    context.mode_ = "FT8";
    context.message_ = "CQ TEST W1AW FN31";
    context.evaluation_utc_ = QDateTime {QDate {2025, 1, 1}, QTime {5, 0}, Qt::UTC};
    CallCandidate sender;
    sender.full_callsign_ = sender.callsign_ = "W1AW";
    sender.dxcc_identity_.value_ = "K";
    context.calls_ << sender;
    bool history_was_scoped {false};
    context.history_ = [&] (CallCandidate const&, HistoryQuery const& query) {
      auto const start = QDateTime {QDate {2025, 1, 1}, QTime {0, 0}, Qt::UTC};
      history_was_scoped = query.dimension_ == HistoryQuery::Dimension::DXCC && query.band_ == "6m"
        && query.mode_ == "FT8" && query.since_ == start && query.until_ == start.addDays (1);
      HistoryFact fact;
      fact.known_ = history_was_scoped;
      return fact;
    };

    auto const plan = settings.policy->evaluate (context);
    QVERIFY (plan.valid ());
    QVERIFY (history_was_scoped);
    QCOMPARE (plan.decisions_.size (), 3);
    for (auto const& match : plan.decisions_) QCOMPARE (match.match_.rule_id_, QString {"wanted-6m"});
  }

  void disabled_rules_are_editable_without_an_active_policy ()
  {
    auto disabled = rule ();
    disabled.definition_.enabled_ = false;
    auto settings = decode_rule_settings (encode_rule_settings ({disabled}));
    QCOMPARE (settings.status, RuleSettingsStatus::Valid);
    QVERIFY ((settings.rules == QList<PolicyRule> {disabled}));
    QVERIFY (!settings.policy);
    QVERIFY (!settings.filters_enabled);
  }

  void missing_watchlists_are_repairable_without_rebuilding_the_profile ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings root {directory.filePath ("watchlist.ini"), QSettings::IniFormat};
    auto builtins = load_decode_rule_profile (root).builtins;
    auto dependent = rule ();
    dependent.definition_.enabled_ = false;
    dependent.definition_.expression_.children_ << predicate (Field::Watchlist, Operator::EqualsAny, {"dx"});
    auto previous = root.value (unified_key).toMap ();
    QVERIFY (!save_decode_rule_profile (root, {dependent}, builtins));
    QCOMPARE (root.value (unified_key).toMap (), previous);
    previous["custom"] = encode_rule_settings ({dependent});
    root.setValue (unified_key, previous);
    auto loaded = load_decode_rule_profile (root);
    QCOMPARE (loaded.status, RuleSettingsStatus::Valid);
    QVERIFY (watchlist_reference_error (loaded.custom.rules, loaded.builtins).contains (dependent.definition_.name_));
    builtins.watchlists = {{"dx", "Renamed DX", {}, {}, {}, {}}};
    QVERIFY (save_decode_rule_profile (root, loaded.custom.rules, builtins));
    QCOMPARE (load_decode_rule_profile (root).builtins.watchlists.first ().name_, QString {"Renamed DX"});
  }

  void versioned_profile_preserves_resources_rule_ids_and_legacy_settings ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("source.ini");
    BuiltinRuleSettings expected;
    auto authored = rule ();
    auto const utc = QDateTime::fromString ("2026-12-09T12:00:00Z", Qt::ISODate);
    {
      QSettings root {file, QSettings::IniFormat};
      root.setValue ("Common/HideToday", true);
      QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::Valid);
      auto old = root.value (unified_key).toMap ();
      old["version"] = 1;
      old.remove ("resources");
      auto options = old.value ("options").toMap ();
      options.remove ("KeepCallersVisible");
      options.remove ("ShowHiddenCallers");
      old["options"] = options;
      root.setValue (unified_key, old);
      root.sync ();
      auto const migrated = load_decode_rule_profile (root);
      QCOMPARE (migrated.status, RuleSettingsStatus::Valid);
      QVERIFY (!migrated.builtins.enabled ("KeepCallersVisible"));
      QVERIFY (migrated.builtins.watchlists.isEmpty ());
      root.sync ();
      QCOMPARE (root.value (unified_key).toMap ().value ("version").toInt (), 3);

      expected = migrated.builtins;
      expected.options["KeepCallersVisible"] = true;
      expected.options["HideToday"] = false;
      expected.watchlists = {{"wanted", "Wanted", {{Operator::Regex, "^EA[68]/W1AW$"}},
                              {{"EA8", "20m"}, {"K", "6m"}}, utc, utc.addDays (1)}};
      expected.subdivisions = {{"EA8/W1AW", {29, "TF"}, utc.addSecs (600)}};
      auto distance = predicate (Field::Distance, Operator::Range, {});
      distance.condition_.maximum_age_seconds_ = 600;
      distance.condition_.has_maximum_ = true;
      distance.condition_.maximum_ = 2500.25;
      auto absolute_dt = predicate (Field::AbsoluteDT, Operator::Range, {});
      absolute_dt.condition_.has_maximum_ = true;
      absolute_dt.condition_.maximum_ = 0.125;
      auto history = predicate (Field::History, Operator::EqualsAny, {"true"});
      history.condition_.history_.dimension_ = HistoryQuery::Dimension::Subdivision;
      history.condition_.history_.criterion_ = HistoryQuery::Criterion::WorkedUnconfirmed;
      history.condition_.history_.confirmation_policy_ = {"lotw-only", {"LoTW"}};
      authored.definition_.expression_.children_ << predicate (Field::Watchlist, Operator::EqualsAny, {"wanted"})
        << predicate (Field::DirectedCQ, Operator::EqualsAny, {"POTA"})
        << predicate (Field::Subdivision, Operator::EqualsAny, {"29:TF"})
        << predicate (Field::FullCallsign, Operator::Regex, {"^EA[68]/W[1,2]AW$"})
        << predicate (Field::ReportedGrid, Operator::IsPresent, {}) << distance << absolute_dt << history;
      authored.actions_[1].cooldown_seconds_ = 120;
      authored.actions_[1].cooldown_group_ = AlertGroup::DXCC;
      auto const bytes = encode_rule_settings ({authored});
      auto downgraded = QJsonDocument::fromJson (bytes).object ();
      QCOMPARE (downgraded.value ("version").toInt (), 3);
      downgraded["version"] = 2;
      QCOMPARE (decode_rule_settings (QJsonDocument {downgraded}.toJson ()).status, RuleSettingsStatus::Invalid);
      QVERIFY (save_decode_rule_profile (root, {authored}, expected));
      QCOMPARE (root.value (unified_key).toMap ().value ("version").toInt (), 3);
    }

    auto const restarted = directory.filePath ("restart.ini");
    QVERIFY (QFile::copy (file, restarted));
    QSettings root {restarted, QSettings::IniFormat};
    auto const loaded = load_decode_rule_profile (root);
    QCOMPARE (loaded.status, RuleSettingsStatus::Valid);
    QVERIFY (loaded.builtins == expected);
    QVERIFY ((loaded.custom.rules == QList<PolicyRule> {authored}));
    QVERIFY (root.value ("Common/HideToday").toBool ());

    auto future = root.value (unified_key).toMap ();
    future["custom"] = QByteArray {R"({"version":5,"rules":[]})"};
    future["options"] = QVariant {};
    root.setValue (unified_key, future);
    QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::UnsupportedVersion);
    QVERIFY (!recover_decode_rule_profile (root));
    QVERIFY (!save_decode_rule_profile (root, {}, expected));
    QCOMPARE (root.value (unified_key).toMap (), future);
  }

  void newer_versions_are_distinct_from_malformed_settings ()
  {
    auto newer = decode_rule_settings (R"({"version":5,"unknown":true})");
    QCOMPARE (newer.status, RuleSettingsStatus::UnsupportedVersion);
    QVERIFY (newer.rules.isEmpty ());
    QVERIFY (!newer.policy);
    for (auto const& malformed : {"{","{}","{\"version\":\"1\",\"rules\":[]}","{\"version\":1,\"rules\":null}","{\"version\":0,\"rules\":[]}"})
      QCOMPARE (decode_rule_settings (malformed).status, RuleSettingsStatus::Invalid);
  }

  void mark_wanted_uses_v4_even_when_an_earlier_rule_needs_v3 ()
  {
    auto alert = rule ();
    alert.actions_[1].cooldown_seconds_ = 120;
    auto marked = rule ();
    marked.definition_.id_ = "mark-wanted";
    marked.actions_ = {{"mark", PolicyActionKind::MarkWanted, ActionScope::Decode, "call-roster", {}}};
    QList<PolicyRule> const rules {alert, marked};

    auto const bytes = encode_rule_settings (rules);
    auto json = QJsonDocument::fromJson (bytes).object ();
    QCOMPARE (json.value ("version").toInt (), 4);
    auto const decoded = decode_rule_settings (bytes);
    QCOMPARE (decoded.status, RuleSettingsStatus::Valid);
    QVERIFY (decoded.rules == rules);
    QCOMPARE (decoded.rules.first ().actions_.size (), 3);

    json["version"] = 3;
    QCOMPARE (decode_rule_settings (QJsonDocument {json}.toJson ()).status, RuleSettingsStatus::Invalid);
  }

  void v1_and_v2_highlight_schema_compatibility ()
  {
    // Legacy v1 rules stay encoded at version 1 for backward compatibility.
    auto const v1_rule = rule ();
    auto const v1_bytes = encode_rule_settings ({v1_rule});
    QCOMPARE (QJsonDocument::fromJson (v1_bytes).object ().value ("version").toInt (), 1);
    auto const v1_decoded = decode_rule_settings (v1_bytes);
    QCOMPARE (v1_decoded.status, RuleSettingsStatus::Valid);
    QVERIFY ((v1_decoded.rules == QList<PolicyRule> {v1_rule}));

    // Using whole-row or foreground actions bumps the encoded schema to version 2.
    auto v2_rule = v1_rule;
    v2_rule.actions_ = {
      {"rbg", PolicyActionKind::Background, ActionScope::Decode, "row", QColor {"#ff224466"}},
      {"rfg", PolicyActionKind::Foreground, ActionScope::Decode, "row", QColor {"#fffefefe"}},
      {"sbg", PolicyActionKind::Background, ActionScope::Decode, "sender", QColor {"#ffffd76b"}},
      {"sfg", PolicyActionKind::Foreground, ActionScope::Decode, "sender", QColor {"#ff111111"}},
    };
    auto const v2_bytes = encode_rule_settings ({v2_rule});
    QCOMPARE (QJsonDocument::fromJson (v2_bytes).object ().value ("version").toInt (), 2);
    auto const v2_decoded = decode_rule_settings (v2_bytes);
    QCOMPARE (v2_decoded.status, RuleSettingsStatus::Valid);
    QVERIFY ((v2_decoded.rules == QList<PolicyRule> {v2_rule}));
    QVERIFY (v2_decoded.policy);

    // Version 1 documents must reject v2-only highlight kinds cleanly.
    auto downgraded = QJsonDocument::fromJson (v2_bytes).object ();
    downgraded.insert ("version", 1);
    QCOMPARE (decode_rule_settings (QJsonDocument {downgraded}.toJson ()).status, RuleSettingsStatus::Invalid);
  }

  void unknown_properties_and_invalid_rules_do_not_partially_load ()
  {
    auto original = rule ();
    auto unknown = QJsonDocument::fromJson (encode_rule_settings ({original})).object ();
    auto items = unknown.value ("rules").toArray ();
    auto additional = items.at (0).toObject ();
    additional.insert ("id", "new-variant");
    additional.insert ("futureProperty", true);
    items.append (additional);
    unknown.insert ("rules", items);
    auto settings = decode_rule_settings (QJsonDocument {unknown}.toJson ());
    QCOMPARE (settings.status, RuleSettingsStatus::Invalid);
    QVERIFY (settings.rules.isEmpty ());
    QVERIFY (!settings.policy);

    auto invalid = original;
    invalid.definition_.id_ = "invalid-regex";
    invalid.definition_.expression_ = predicate (Field::Message, Operator::Regex, {"["});
    settings = decode_rule_settings (encode_rule_settings ({original, invalid}));
    QCOMPARE (settings.status, RuleSettingsStatus::Invalid);
    QVERIFY (settings.rules.isEmpty ());
    QVERIFY (!settings.policy);
  }

  void backend_predicates_without_an_editor_control_are_rejected ()
  {
    auto unsupported = rule ();
    unsupported.definition_.expression_.children_.first ().condition_.operator_ = Operator::Contains;
    QVERIFY (PolicySet {{unsupported}}.valid ());
    auto settings = decode_rule_settings (encode_rule_settings ({unsupported}));
    QCOMPARE (settings.status, RuleSettingsStatus::Invalid);
    QVERIFY (settings.rules.isEmpty ());
    QVERIFY (!settings.policy);
  }

  void v3_hidden_stations_migration_roundtrip_and_downgrade_protection ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const ignore_path = directory.filePath ("ignore.list");
    {
      QFile file {ignore_path};
      QVERIFY (file.open (QIODevice::WriteOnly | QIODevice::Text));
      file.write ("W1AW/4KY,\nkd0bto,\nW1AW/4KY,\ninvalid,\n");
    }

    // Legacy profile with HideIgnored=false imports ignore.list entries paused (no unexpected hiding).
    {
      QSettings root {directory.filePath ("paused.ini"), QSettings::IniFormat};
      root.setValue ("Configuration/Blacklist1", "TEST");
      root.setValue ("Configuration/Blacklisted", false);
      root.setValue ("Common/HideIgnored", false);
      auto const profile = load_decode_rule_profile (root, ignore_path);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QCOMPARE (profile.imported_paused_ignore_entries, 2);
      QCOMPARE (profile.builtins.hidden_stations.size (), 2);
      QCOMPARE (profile.builtins.active_hidden_station_count (), 0);
      QCOMPARE (profile.builtins.paused_hidden_station_count (), 2);
      QVERIFY (!profile.builtins.matches_hidden_station (QStringLiteral ("W1AW/4KY")));
      QVERIFY (!profile.builtins.enabled ("Blacklisted"));
      QVERIFY (!profile.builtins.enabled ("ShowHiddenCallers"));
    }

    // Legacy profile with HideIgnored=true imports ignore.list entries active, leaving ignore.list intact.
    {
      auto const ini = directory.filePath ("active.ini");
      QSettings root {ini, QSettings::IniFormat};
      root.setValue ("Common/HideIgnored", true);
      auto profile = load_decode_rule_profile (root, ignore_path);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QCOMPARE (profile.imported_paused_ignore_entries, 0);
      QCOMPARE (profile.builtins.active_hidden_station_count (), 2);
      QVERIFY (profile.builtins.matches_hidden_station (QStringLiteral ("W1AW/4KY")));
      QVERIFY (!profile.builtins.matches_hidden_station (QStringLiteral ("W1AW/8OH")));

      // Upgrade KD0BTO to include portable versions and round-trip through v3.
      profile.builtins.hidden_stations[1].include_portable_ = true;
      profile.builtins.options["ShowHiddenCallers"] = true;
      profile.builtins.hidden_stations << HiddenStationEntry {"K1A/VP2E", true, true, false, "K1A"};
      QVERIFY (save_decode_rule_profile (root, {}, profile.builtins));

      auto const reopened = load_decode_rule_profile (root, ignore_path);
      QCOMPARE (reopened.status, RuleSettingsStatus::Valid);
      QVERIFY (reopened.builtins == profile.builtins);
      QVERIFY (reopened.builtins.matches_hidden_station (QStringLiteral ("PJ2/KD0BTO")));
      QVERIFY (reopened.builtins.matches_hidden_station (QStringLiteral ("KD0BTO/PJ2")));
      QVERIFY (reopened.builtins.matches_hidden_station (QStringLiteral ("K1A/P")));
      QVERIFY (!reopened.builtins.matches_hidden_station (QStringLiteral ("VP2E/P")));
      QVERIFY (reopened.builtins.enabled ("ShowHiddenCallers"));

      // Future v4 profile is rejected as UnsupportedVersion and never overwritten.
      auto future = root.value (unified_key).toMap ();
      future["version"] = 4;
      root.setValue (unified_key, future);
      QCOMPARE (load_decode_rule_profile (root, ignore_path).status, RuleSettingsStatus::UnsupportedVersion);
      QVERIFY (!save_decode_rule_profile (root, {}, profile.builtins));
      QVERIFY (QFileInfo::exists (ignore_path));
    }

    // Upgrading an existing v2 profile imports ignore.list once and persists v3 immediately.
    {
      auto const v2_path = directory.filePath ("v2.ini");
      QSettings root {v2_path, QSettings::IniFormat};
      QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::Valid);
      root.setValue (unified_key, v2_document (root.value (unified_key).toMap ()));
      root.sync ();

      auto const upgraded = load_decode_rule_profile (root, ignore_path);
      QCOMPARE (upgraded.status, RuleSettingsStatus::Valid);
      QCOMPARE (upgraded.imported_paused_ignore_entries, 2);
      QCOMPARE (upgraded.builtins.hidden_stations.size (), 2);
      root.sync ();
      QCOMPARE (root.value (unified_key).toMap ().value ("version").toInt (), 3);

      // Subsequent changes or removal of legacy ignore.list must not re-import into the v3 profile.
      auto const changed_ignore = directory.filePath ("changed-ignore.list");
      {
        QFile file {changed_ignore};
        QVERIFY (file.open (QIODevice::WriteOnly | QIODevice::Text));
        file.write ("K9NEW,\n");
      }
      auto const copy = directory.filePath ("v2-upgraded-copy.ini");
      QVERIFY (QFile::copy (v2_path, copy));
      QSettings reopened {copy, QSettings::IniFormat};
      auto const reloaded = load_decode_rule_profile (reopened, changed_ignore);
      QCOMPARE (reloaded.status, RuleSettingsStatus::Valid);
      QCOMPARE (reloaded.imported_paused_ignore_entries, 0);
      QVERIFY (reloaded.builtins.hidden_stations == upgraded.builtins.hidden_stations);
      QVERIFY (!reloaded.builtins.matches_hidden_station (QStringLiteral ("K9NEW")));
    }

    // Run the migration against a readable profile whose backend rejects writes.
    {
      auto const format = QSettings::registerFormat ("profile",
        [] (QIODevice& device, QSettings::SettingsMap& settings) {
          QDataStream stream {&device};
          stream >> settings;
          return stream.status () == QDataStream::Ok;
        },
        [] (QIODevice& device, QSettings::SettingsMap const& settings) {
          if (reject_settings_writes) return false;
          QDataStream stream {&device};
          stream << settings;
          return stream.status () == QDataStream::Ok;
        });
      QVERIFY (format != QSettings::InvalidFormat);
      auto const path = directory.filePath ("v2.profile");
      QVariantMap v2_doc;
      {
        QSettings seed {path, format};
        QCOMPARE (load_decode_rule_profile (seed).status, RuleSettingsStatus::Valid);
        v2_doc = v2_document (seed.value (unified_key).toMap ());
        seed.setValue (unified_key, v2_doc);
        seed.sync ();
        QCOMPARE (seed.status (), QSettings::NoError);
      }
      QSettings root {path, format};
      {
        reject_settings_writes = true;
        auto allow_writes = qScopeGuard ([] { reject_settings_writes = false; });
        auto const pending = load_decode_rule_profile (root, ignore_path);
        QCOMPARE (pending.status, RuleSettingsStatus::MigrationPending);
        QCOMPARE (pending.builtins.paused_hidden_station_count (), 2);

        auto const copy = directory.filePath ("after-failure.profile");
        QVERIFY (QFile::copy (path, copy));
        QSettings reopened {copy, format};
        QCOMPARE (reopened.value (unified_key).toMap (), v2_doc);
      }
      QCOMPARE (load_decode_rule_profile (root, ignore_path).status, RuleSettingsStatus::Valid);
      auto const copy = directory.filePath ("after-retry.profile");
      QVERIFY (QFile::copy (path, copy));
      QSettings reopened {copy, format};
      QCOMPARE (reopened.value (unified_key).toMap ().value ("version").toInt (), 3);
      auto const migrated = load_decode_rule_profile (reopened);
      QCOMPARE (migrated.status, RuleSettingsStatus::Valid);
      QCOMPARE (migrated.builtins.paused_hidden_station_count (), 2);
    }
  }

  void legacy_ignore_import_retries_and_retains_skip_only_settings_data ()
  {
    QTest::addColumn<bool> ("unified");
    QTest::newRow ("legacy") << false;
    QTest::newRow ("v2") << true;
  }

  void legacy_ignore_import_retries_and_retains_skip_only_settings ()
  {
    QFETCH (bool, unified);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const profile_path = directory.filePath ("profile.ini");
    auto const ignore_path = directory.filePath ("ignore.list");
    QSettings root {profile_path, QSettings::IniFormat};
    root.setValue ("Common/IgnoreIgnored", true);
    root.setValue (authored_key, encode_rule_settings ({rule ()}));
    if (unified)
      {
        QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::Valid);
        root.setValue (unified_key, v2_document (root.value (unified_key).toMap ()));
      }
    root.sync ();
    QCOMPARE (root.status (), QSettings::NoError);
    auto const original = root.value (unified_key);

    QVERIFY (QDir {}.mkdir (ignore_path));
    auto const pending = load_decode_rule_profile (root, ignore_path);
    QCOMPARE (pending.status, RuleSettingsStatus::MigrationPending);
    QVERIFY (pending.custom.rules == QList<PolicyRule> {rule ()});
    QVERIFY (!save_decode_rule_profile (root, {}, pending.builtins));
    QCOMPARE (root.value (unified_key), original);

    QVERIFY (QDir {}.rmdir (ignore_path));
    {
      QFile list {ignore_path};
      QVERIFY (list.open (QIODevice::WriteOnly));
      QCOMPARE (list.write ("K1ABC,\n"), 7);
    }
    auto const migrated = load_decode_rule_profile (root, ignore_path);
    QCOMPARE (migrated.status, RuleSettingsStatus::Valid);
    QVERIFY (migrated.custom.rules == pending.custom.rules);

    auto const copy = directory.filePath ("reopened.ini");
    QVERIFY (QFile::copy (profile_path, copy));
    QSettings reloaded {copy, QSettings::IniFormat};
    auto const profile = load_decode_rule_profile (reloaded);
    QCOMPARE (profile.status, RuleSettingsStatus::Valid);
    QCOMPARE (profile.builtins.active_hidden_station_count (), 0);
    QCOMPARE (profile.builtins.active_skip_only_station_count (), 1);
    QCOMPARE (profile.builtins.paused_hidden_station_count (), 0);
    QVERIFY (!profile.builtins.matches_hidden_station (QStringLiteral ("K1ABC")));
    QVERIFY (profile.builtins.skips_station (QStringLiteral ("K1ABC")));
    QVERIFY (!profile.builtins.skips_station (QStringLiteral ("K1ABC/P")));
    QVERIFY (profile.builtins.skips_station (QStringLiteral ("K1ABC/P"), true));
    QVERIFY (!profile.builtins.skips_station (QStringLiteral ("K1XYZ"), true));
  }

  void v2_resources_at_the_size_limit_migrate_and_reopen ()
  {
    constexpr int resource_limit = 2 * 1024 * 1024;
    auto const sender = [] (int size) {
      return QJsonObject {{"operation", "equals-any"}, {"pattern", QString (size, QLatin1Char ('A'))}};
    };
    auto const encode = [] (QJsonArray const& senders) {
      QJsonObject watchlist {{"id", "test"}, {"name", "Test"}, {"senders", senders}, {"slots", QJsonArray {}}};
      QJsonObject resources {{"watchlists", QJsonArray {watchlist}}, {"subdivisions", QJsonArray {}}};
      return QJsonDocument {resources}.toJson (QJsonDocument::Compact);
    };
    constexpr int sender_count = 512;
    auto const sender_overhead = QJsonDocument {sender (0)}.toJson (QJsonDocument::Compact).size () + 1;
    auto const pattern_bytes = resource_limit - encode ({}).size () - sender_count * sender_overhead + 1;
    QJsonArray senders;
    for (int index = 0; index < sender_count; ++index)
      senders << sender (pattern_bytes / sender_count + (index < pattern_bytes % sender_count));
    auto const resources = encode (senders);
    QCOMPARE (resources.size (), resource_limit);

    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const path = directory.filePath ("profile.ini");
    auto const ignore_path = directory.filePath ("ignore.list");
    {
      QFile list {ignore_path};
      QVERIFY (list.open (QIODevice::WriteOnly));
      QCOMPARE (list.write ("K1ABC,\n"), 7);
    }
    QSettings root {path, QSettings::IniFormat};
    QCOMPARE (load_decode_rule_profile (root).status, RuleSettingsStatus::Valid);
    auto v2 = v2_document (root.value (unified_key).toMap ());
    v2["resources"] = resources;
    v2["custom"] = encode_rule_settings ({rule ()});
    root.setValue (unified_key, v2);
    root.sync ();
    QCOMPARE (root.status (), QSettings::NoError);

    auto const migrated = load_decode_rule_profile (root, ignore_path);
    QCOMPARE (migrated.status, RuleSettingsStatus::Valid);
    QVERIFY (migrated.custom.rules == QList<PolicyRule> {rule ()});
    QCOMPARE (migrated.builtins.watchlists.size (), 1);
    QCOMPARE (migrated.builtins.watchlists.front ().senders_.size (), senders.size ());
    QCOMPARE (migrated.builtins.paused_hidden_station_count (), 1);

    auto over_limit = migrated.builtins;
    over_limit.watchlists.front ().senders_ << SenderPattern {Operator::EqualsAny, "W1AW"};
    QVERIFY (!save_decode_rule_profile (root, migrated.custom.rules, over_limit));

    auto const copy = directory.filePath ("reopened.ini");
    QVERIFY (QFile::copy (path, copy));
    QSettings reloaded {copy, QSettings::IniFormat};
    auto const profile = load_decode_rule_profile (reloaded);
    QCOMPARE (profile.status, RuleSettingsStatus::Valid);
    QVERIFY (profile.custom.rules == migrated.custom.rules);
    QVERIFY (profile.builtins == migrated.builtins);
  }

  void legacy_ignore_overflow_dual_flags_and_fresh_profile_boundaries ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());

    // >4,096 distinct stations in ignore.list fails migration cleanly without leaving 4,097 in memory.
    auto const overflow_ignore = directory.filePath ("overflow-ignore.list");
    {
      QFile file {overflow_ignore};
      QVERIFY (file.open (QIODevice::WriteOnly | QIODevice::Text));
      for (int i = 0; i < maximum_hidden_stations + 1; ++i)
        file.write (QStringLiteral ("K%1%2%3%4,\n")
          .arg (i % 10)
          .arg (QChar {'A' + (i / 10) % 26})
          .arg (QChar {'A' + (i / 260) % 26})
          .arg (QChar {'A' + (i / 6760) % 26}).toUtf8 ());
    }
    {
      QSettings root {directory.filePath ("overflow.ini"), QSettings::IniFormat};
      root.setValue ("Common/HideIgnored", true);
      auto const pending = load_decode_rule_profile (root, overflow_ignore);
      QCOMPARE (pending.status, RuleSettingsStatus::MigrationPending);
      QVERIFY (pending.builtins.hidden_stations.isEmpty ());
    }

    // Fresh/reset profile (no legacy Configuration/Common keys) does not reimport shared ignore.list.
    auto const small_ignore = directory.filePath ("small-ignore.list");
    {
      QFile file {small_ignore};
      QVERIFY (file.open (QIODevice::WriteOnly | QIODevice::Text));
      file.write ("W1AW/P,\n");
    }
    {
      QSettings fresh {directory.filePath ("fresh.ini"), QSettings::IniFormat};
      auto const profile = load_decode_rule_profile (fresh, small_ignore);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QVERIFY (profile.builtins.hidden_stations.isEmpty ());
      QCOMPARE (profile.imported_paused_ignore_entries, 0);
    }

    // Migrated profile with both HideIgnored and IgnoreIgnored preserves base-call Wait & Reply/Call matching.
    {
      QSettings dual {directory.filePath ("dual.ini"), QSettings::IniFormat};
      dual.setValue ("Common/HideIgnored", true);
      dual.setValue ("Common/IgnoreIgnored", true);
      auto const profile = load_decode_rule_profile (dual, small_ignore);
      QCOMPARE (profile.status, RuleSettingsStatus::Valid);
      QVERIFY (profile.builtins.matches_hidden_station (QStringLiteral ("W1AW/P")));
      QVERIFY (!profile.builtins.matches_hidden_station (QStringLiteral ("W1AW")));
      QVERIFY (profile.builtins.skips_station (QStringLiteral ("W1AW/P")));
      QVERIFY (!profile.builtins.skips_station (QStringLiteral ("W1AW")));
      QVERIFY (profile.builtins.skips_station (QStringLiteral ("W1AW"), true));
    }

    QCOMPARE (legacy_switch_settings_key (QStringLiteral ("Blacklisted")), QStringLiteral ("Configuration/Blacklisted"));
    QCOMPARE (legacy_switch_settings_key (QStringLiteral ("Whitelisted")), QStringLiteral ("Configuration/Whitelisted"));
    QCOMPARE (legacy_switch_settings_key (QStringLiteral ("HideEU")), QStringLiteral ("Common/HideEU"));
    QVERIFY (is_valid_hidden_station_callsign (QStringLiteral ("W1AW/4KY")));
    QVERIFY (!is_valid_hidden_station_callsign (QStringLiteral ("W1ÄW")));
    QVERIFY (!is_valid_hidden_station_callsign (QStringLiteral ("ABC")));
  }
};

QTEST_GUILESS_MAIN (TestDecodeRuleSettings)
#include "test_decode_rule_settings.moc"
