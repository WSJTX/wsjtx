#include <QtTest>
#include <algorithm>

#include "DecodeRuleActions.hpp"

using namespace DecodeRules;

class TestDecodeRuleActions : public QObject
{
  Q_OBJECT

  static PolicyAction action (QString id, PolicyActionKind kind, QString target = "main")
  {
    PolicyAction result;
    result.id_ = id;
    result.kind_ = kind;
    result.target_ = target;
    return result;
  }

  static PolicyRule rule (QString id, QList<PolicyAction> actions, int priority = 0)
  {
    PolicyRule result;
    result.definition_.id_ = id;
    result.definition_.name_ = id;
    result.definition_.pattern_ = "CQ";
    result.actions_ = actions;
    result.priority_ = priority;
    return result;
  }

private Q_SLOTS:
  void editor_resolves_visibility_color_and_audio_independently ()
  {
    auto orange = action ("color", PolicyActionKind::Background, "sender");
    orange.color_ = QColor {Qt::yellow};
    auto blue = orange;
    blue.color_ = QColor {Qt::blue};
    auto wanted = rule ("wanted", {orange, action ("notify", PolicyActionKind::Notify, "Wanted")});
    auto weak = rule ("weak", {blue, action ("hide", PolicyActionKind::SuppressVisibility, "band-activity"),
                               action ("notify", PolicyActionKind::Notify, "DXcall")});
    auto exception = rule ("exception", {action ("show", PolicyActionKind::AllowVisibility, "band-activity")});
    DecodeContext context;
    context.message_ = "CQ K1ABC FN42";

    auto const decisions = [&] (QList<PolicyRule> const& rules) {
      return editor_rule_effects (evaluate_editor_rules (PolicySet {rules}, context));
    };
    auto const hidden = decisions ({wanted, weak, exception});
    QVERIFY (hidden.hide);
    QCOMPARE (hidden.sender_background, orange.color_);
    QCOMPARE (hidden.alert, QString {"Wanted"});

    auto const shown = decisions ({exception, weak, wanted});
    QVERIFY (!shown.hide);
    QCOMPARE (shown.sender_background, blue.color_);
    QCOMPARE (shown.alert, QString {"DXcall"});
  }

  void alert_cooldown_starts_on_acceptance_and_preview_is_read_only ()
  {
    using State = AlertCooldown::State;
    using namespace std::chrono;
    auto now = AlertCooldown::Clock::time_point {};
    AlertCooldown cooldown {[&] {return now;}};
    DecodeContext reception;
    reception.band_ = "20m";
    reception.mode_ = "FT8";
    CallCandidate sender;
    sender.full_callsign_ = "EA8/W1AW";
    sender.is_target_ = true;
    sender.grid_ = "IL18";
    sender.provenance_[Field::Grid] = {FactSource::Decode};
    reception.calls_ = {sender};
    EditorRuleEffects effects;
    effects.alert = "Wanted";
    effects.alert_rule_id = "wanted";
    effects.cooldown_seconds = 10;

    auto const key = alert_cooldown_key (effects, reception);
    QVERIFY (key.has_value ());
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::Ready);
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::Ready);
    QVERIFY (cooldown.begin (key, effects.cooldown_seconds));
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::Pending);
    QVERIFY (!cooldown.begin (key, effects.cooldown_seconds));
    now += seconds {20};
    cooldown.finish (key, false);
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::Ready);
    QVERIFY (cooldown.begin (key, effects.cooldown_seconds));
    now += seconds {20};
    cooldown.finish (key, true);
    now += milliseconds {9999};
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::CoolingDown);
    QVERIFY (!cooldown.begin (key, effects.cooldown_seconds));

    auto edited = effects;
    edited.alert = "DXcall";
    QCOMPARE (cooldown.state (alert_cooldown_key (edited, reception), edited.cooldown_seconds), State::CoolingDown);
    edited.cooldown_seconds = 5;
    QVERIFY (cooldown.begin (key, edited.cooldown_seconds));
    cooldown.finish (key, false);
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::CoolingDown);

    auto other = reception;
    other.mode_ = "FT4";
    QCOMPARE (cooldown.state (alert_cooldown_key (effects, other), effects.cooldown_seconds), State::Ready);
    other = reception;
    other.band_ = "6m";
    QCOMPARE (cooldown.state (alert_cooldown_key (effects, other), effects.cooldown_seconds), State::Ready);
    other = reception;
    other.calls_[0].full_callsign_ = "W1AW";
    QCOMPARE (cooldown.state (alert_cooldown_key (effects, other), effects.cooldown_seconds), State::Ready);
    auto other_rule = effects;
    other_rule.alert_rule_id = "independent";
    QCOMPARE (cooldown.state (alert_cooldown_key (other_rule, reception), effects.cooldown_seconds), State::Ready);
    other.playback_ = true;
    QVERIFY (!alert_cooldown_key (effects, other));
    now += milliseconds {1};
    QCOMPARE (cooldown.state (key, effects.cooldown_seconds), State::Ready);
    edited.cooldown_seconds = 120;
    QCOMPARE (cooldown.state (key, edited.cooldown_seconds), State::CoolingDown);
    QVERIFY (cooldown.begin (key, effects.cooldown_seconds));
    cooldown.finish (key, true);

    effects.cooldown_group = AlertGroup::Grid;
    other = reception;
    other.calls_[0].full_callsign_ = "EA8/VE3XYZ";
    QVERIFY (alert_cooldown_key (effects, other) == alert_cooldown_key (effects, reception));
    other.calls_[0].grid_ = "IL28";
    QVERIFY (alert_cooldown_key (effects, other) != alert_cooldown_key (effects, reception));
    other.calls_[0].provenance_.clear ();
    QVERIFY (!alert_cooldown_key (effects, other));

    effects.cooldown_group = AlertGroup::DXCC;
    int lookups = 0;
    other.geography_ = [&] (CallCandidate& candidate) {++lookups; candidate.dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, "EA8"};};
    QVERIFY (alert_cooldown_key (effects, other));
    QCOMPARE (lookups, 1);
    effects.cooldown_seconds = 0;
    QVERIFY (!alert_cooldown_key (effects, other));
    QCOMPARE (lookups, 1);
  }

  void editor_combines_wanted_reasons_without_treating_alerts_as_wanted ()
  {
    auto const marked = action ("mark", PolicyActionKind::MarkWanted, "call-roster");
    auto primary = rule ("primary", {marked}, 10);
    primary.definition_.name_ = "Needed island";
    auto fallback = rule ("fallback", {marked});
    fallback.definition_.name_.clear ();
    auto disabled = rule ("disabled", {marked});
    disabled.definition_.enabled_ = false;
    auto unrelated = rule ("unrelated", {marked});
    unrelated.definition_.pattern_ = "W9XYZ";
    auto const notify = rule ("notify-only", {action ("notify", PolicyActionKind::Notify, "Wanted")});
    auto const context = context_for_message ("CQ K1ABC");

    auto const plan = evaluate_editor_rules (PolicySet {{notify, primary, fallback, disabled, unrelated}}, context, false);
    QVERIFY (plan.valid ());
    auto const effects = editor_rule_effects (plan);
    QCOMPARE (effects.wanted_rule_names, (QStringList {"Needed island", "fallback"}));
    QCOMPARE (effects.alert, QString {"Wanted"});
    QCOMPARE (effects.alert_rule_id, QString {"notify-only"});
    QVERIFY (editor_rule_effects (evaluate_editor_rules (PolicySet {{notify}}, context)).wanted_rule_names.isEmpty ());
  }

  void editor_sender_negation_cannot_match_the_destination_or_a_missing_sender ()
  {
    auto exclude = rule ("except", {action ("hide", PolicyActionKind::SuppressVisibility, "band-activity")});
    exclude.definition_.mode_ = PatternMode::Structured;
    Expression call;
    call.kind_ = Expression::Kind::Predicate;
    call.condition_.field_ = Field::FullCallsign;
    call.condition_.operator_ = Operator::EqualsAny;
    call.condition_.values_ = QStringList {"K1ABC"};
    exclude.definition_.expression_.kind_ = Expression::Kind::Not;
    exclude.definition_.expression_.children_ << call;
    PolicySet policy {{exclude}};
    QVERIFY (policy.valid ());

    DecodeContext context;
    CallCandidate destination;
    destination.full_callsign_ = "W9XYZ";
    CallCandidate sender;
    sender.full_callsign_ = "K1ABC";
    sender.is_target_ = true;
    context.calls_ = {destination, sender};
    QVERIFY (!editor_rule_effects (evaluate_editor_rules (policy, context)).hide);
    context.calls_.removeLast ();
    auto const missing = evaluate_editor_rules (policy, context);
    QVERIFY (!editor_rule_effects (missing).hide);
    QVERIFY (std::any_of (missing.evaluation_.explanations_.cbegin (), missing.evaluation_.explanations_.cend (), [] (auto const& item) {
      return item.kind_ == Expression::Kind::Not && item.outcome_ == Truth::Unknown;
    }));
    sender.full_callsign_ = "K2ABC";
    context.calls_ << sender;
    QVERIFY (editor_rule_effects (evaluate_editor_rules (policy, context)).hide);
  }

  void semantic_reasons_are_additive_without_appearance ()
  {
    auto wanted = rule ("needed", {});
    wanted.definition_.mode_ = PatternMode::Structured;
    Condition condition;
    condition.field_ = Field::Callsign;
    condition.operator_ = Operator::EqualsAny;
    condition.values_ = QStringList {"K1ABC"};
    wanted.definition_.conditions_ << condition;
    AnnotationDefinition reason;
    reason.category_ = AnnotationCategory::NeededEntity;
    reason.query_.dimension_ = HistoryQuery::Dimension::DXCC;
    reason.query_.band_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    wanted.annotations_ << reason;
    auto duplicate = wanted;
    duplicate.definition_.id_ = "also-needed";
    duplicate.priority_ = 100;
    auto independent = wanted;
    independent.definition_.id_ = "wanted";
    independent.annotations_.first ().category_ = AnnotationCategory::UserWanted;
    independent.actions_ << action ("hide", PolicyActionKind::SuppressVisibility)
                         << action ("report", PolicyActionKind::AllowReporting, "psk")
                         << action ("notify", PolicyActionKind::Notify, "audio");
    DecodeContext context;
    context.band_ = "6m";
    CallCandidate candidate;
    candidate.callsign_ = candidate.full_callsign_ = "K1ABC";
    candidate.dxcc_identity_.value_ = "K";
    context.calls_ << candidate;
    PolicySet policies {{wanted, duplicate, independent}};
    QVERIFY2 (policies.valid (), qPrintable (policies.errors ().join ('\n')));
    auto plan = policies.evaluate (context, false);
    QVERIFY (plan.valid ());
    QCOMPARE (plan.annotations_.size (), 2);
    QCOMPARE (plan.annotations_.first ().source_rules_, (QStringList {"needed", "also-needed"}));
    QCOMPARE (plan.annotations_.first ().scope_.band_, QString {"6m"});
    QCOMPARE (plan.annotations_.first ().station_, QString {"K1ABC"});
    QVERIFY (!plan.annotations_.first ().subject_.isEmpty ());
    QVERIFY (!plan.annotations_.first ().explanations_.isEmpty ());
    QVERIFY (plan.evaluation_.explanations_.isEmpty ());
    QVERIFY (plan.evaluation_.diagnostics_.isEmpty ());
    QCOMPARE (plan.decisions_.size (), 3);
    auto annotations_only = PolicySet {{wanted}}.evaluate (context);
    QCOMPARE (annotations_only.annotations_.size (), 1);
    QVERIFY (annotations_only.decisions_.isEmpty ());

    context.calls_[0].dxcc_identity_ = {};
    int lookups = 0;
    context.geography_ = [&] (CallCandidate& call) {
      ++lookups;
      call.dxcc_identity_.value_ = "K";
    };
    auto const lazy = policies.evaluate (context, false);
    QCOMPARE (lazy.annotations_.size (), plan.annotations_.size ());
    QCOMPARE (lazy.annotations_.first ().subject_, plan.annotations_.first ().subject_);
    QCOMPARE (lookups, 1);
    QVERIFY (!context.calls_.first ().dxcc_identity_.valid ());
  }

  void annotations_require_valid_subject_and_scope ()
  {
    auto policy = rule ("invalid", {});
    policy.annotations_ << AnnotationDefinition {};
    QVERIFY (!PolicySet {{policy}}.valid ());
    policy.definition_.mode_ = PatternMode::Structured;
    Condition missing;
    missing.field_ = Field::Callsign;
    missing.operator_ = Operator::IsMissing;
    policy.definition_.conditions_ << missing;
    auto plan = PolicySet {{policy}}.evaluate (DecodeContext {});
    QVERIFY (!plan.valid ());
    QVERIFY (plan.annotations_.isEmpty ());
    policy.annotations_.first ().query_.time_.kind_ = TimeSelector::Kind::Interval;
    QVERIFY (!PolicySet {{policy}}.valid ());
  }

  void annotation_evidence_excludes_disabled_unmatched_and_unrelated_rules ()
  {
    Condition call;
    call.field_ = Field::Callsign;
    call.operator_ = Operator::EqualsAny;
    call.values_ = QStringList {"K1ABC"};
    auto annotated = rule ("annotated", {});
    annotated.definition_.mode_ = PatternMode::Structured;
    annotated.definition_.conditions_ << call;
    annotated.annotations_ << AnnotationDefinition {};
    auto disabled = annotated;
    disabled.definition_.id_ = "disabled";
    disabled.definition_.enabled_ = false;
    auto unmatched = annotated;
    unmatched.definition_.id_ = "unmatched";
    unmatched.definition_.conditions_.first ().values_ = QStringList {"W1AW"};
    auto unrelated = annotated;
    unrelated.definition_.id_ = "unrelated";
    unrelated.annotations_.clear ();
    unrelated.actions_ << action ("alert", PolicyActionKind::Notify);
    PolicySet policies {{annotated, disabled, unmatched, unrelated}};
    auto const context = context_for_message ("CQ K1ABC FN42");
    auto const plan = policies.evaluate (context, false);
    QVERIFY (plan.valid ());
    QCOMPARE (plan.annotations_.size (), 1);
    QVERIFY (plan.evaluation_.diagnostics_.isEmpty ());
    QVERIFY (plan.evaluation_.explanations_.isEmpty ());
    QVERIFY (!plan.evaluation_.matched_evidence_.isEmpty ());
    for (auto const& evidence : plan.evaluation_.matched_evidence_) QCOMPARE (evidence.rule_index_, 0);
    QCOMPARE (plan.decisions_.size (), 1);
    auto const explained = policies.evaluate (context, true);
    QVERIFY (!explained.evaluation_.explanations_.isEmpty ());
    QVERIFY (!explained.evaluation_.diagnostics_.isEmpty ());
  }

  void annotation_and_action_contributions_share_the_output_limit ()
  {
    Condition present;
    present.field_ = Field::Callsign;
    present.operator_ = Operator::IsPresent;
    auto policy = rule ("bounded", {action ("alert", PolicyActionKind::Notify)});
    policy.definition_.mode_ = PatternMode::Structured;
    policy.definition_.conditions_ << present;
    for (int i = 1; i < PolicySet::maximum_actions_per_rule; ++i)
      policy.annotations_ << AnnotationDefinition {};

    DecodeContext context;
    for (int i = 0; i < PolicySet::maximum_candidates; ++i)
      {
        CallCandidate candidate;
        candidate.callsign_ = candidate.full_callsign_ = QString {"K%1ABC"}.arg (i);
        context.calls_ << candidate;
      }
    QList<PolicyRule> rules;
    auto const rules_at_limit = PolicySet::maximum_proposals
      / (PolicySet::maximum_candidates * PolicySet::maximum_actions_per_rule);
    for (int i = 0; i < rules_at_limit; ++i)
      {
        policy.definition_.id_ = QString::number (i);
        rules << policy;
      }
    auto plan = PolicySet {rules}.evaluate (context, false);
    QVERIFY2 (plan.valid (), qPrintable (plan.errors_.join ('\n')));
    QCOMPARE (plan.annotations_.size (), PolicySet::maximum_candidates);
    QCOMPARE (plan.annotations_.first ().source_rules_.size (), rules_at_limit);
    auto const explanations_per_match = plan.evaluation_.matched_evidence_.size ()
      / plan.evaluation_.matches_.size ();
    QCOMPARE (plan.annotations_.first ().explanations_.size (), explanations_per_match * rules_at_limit);
    QVERIFY (!plan.proposals_.isEmpty ());
    QVERIFY (!plan.decisions_.isEmpty ());

    policy.definition_.id_ = "overflow";
    rules << policy;
    plan = PolicySet {rules}.evaluate (context, false);
    QVERIFY (!plan.valid ());
    QVERIFY (plan.errors_.join ('\n').contains ("proposal count"));
    QVERIFY (plan.annotations_.isEmpty ());
    QVERIFY (plan.proposals_.isEmpty ());
    QVERIFY (plan.decisions_.isEmpty ());
  }

  void annotation_evidence_has_an_independent_copy_limit ()
  {
    Condition present;
    present.field_ = Field::Callsign;
    present.operator_ = Operator::IsPresent;
    auto policy = rule ("evidence", {});
    policy.definition_.mode_ = PatternMode::Structured;
    for (int i = 0; i < 256; ++i) policy.definition_.conditions_ << present;
    for (int i = 0; i < PolicySet::maximum_actions_per_rule; ++i)
      {
        AnnotationDefinition annotation;
        annotation.query_.band_ = QString {"band-%1"}.arg (i);
        policy.annotations_ << annotation;
      }
    DecodeContext context;
    context.message_ = "CQ";
    for (int i = 0; i < 9; ++i)
      {
        CallCandidate candidate;
        candidate.callsign_ = candidate.full_callsign_ = QString {"K%1ABC"}.arg (i);
        context.calls_ << candidate;
      }
    PolicySet policies {{rule ("first", {action ("alert", PolicyActionKind::Notify)}), policy}};
    QVERIFY2 (policies.valid (), qPrintable (policies.errors ().join ('\n')));
    auto const plan = policies.evaluate (context, false);
    QVERIFY (!plan.valid ());
    QVERIFY (plan.errors_.join ('\n').contains ("explanation count"));
    QVERIFY (plan.annotations_.isEmpty ());
    QVERIFY (plan.proposals_.isEmpty ());
    QVERIFY (plan.decisions_.isEmpty ());
  }

  void channels_and_destinations_are_independent ()
  {
    PolicySet policies {{rule ("wanted", {
      action ("hide", PolicyActionKind::SuppressVisibility),
      action ("report", PolicyActionKind::AllowReporting, "psk"),
      action ("private", PolicyActionKind::SuppressReporting, "other"),
      action ("alert", PolicyActionKind::Notify, "audio")})}};
    QVERIFY (policies.valid ());
    auto plan = policies.evaluate (context_for_message ("CQ K1ABC FN42"));
    QVERIFY (plan.valid ());
    QCOMPARE (plan.decisions_.size (), 4);
    QCOMPARE (plan.decisions_.at (1).action_.kind_, PolicyActionKind::AllowReporting);
    QCOMPARE (plan.decisions_.at (2).action_.kind_, PolicyActionKind::SuppressReporting);
    QCOMPARE (plan.decisions_.at (3).action_.kind_, PolicyActionKind::Notify);
  }

  void priority_and_declaration_order_resolve_conflicts ()
  {
    PolicySet policies {{
      rule ("ordinary", {action ("hide", PolicyActionKind::SuppressVisibility)}),
      rule ("exception", {action ("show", PolicyActionKind::AllowVisibility)}, 10),
      rule ("later", {action ("hide", PolicyActionKind::SuppressVisibility)}, 10)}};
    auto plan = policies.evaluate (context_for_message ("CQ K1ABC"));
    QCOMPARE (plan.proposals_.size (), 3);
    QCOMPARE (plan.decisions_.size (), 1);
    QCOMPARE (plan.decisions_.first ().match_.rule_id_, QString {"exception"});
    QVERIFY (!plan.proposals_.at (0).selected_);
    QVERIFY (plan.proposals_.at (1).selected_);
    QVERIFY (!plan.proposals_.at (2).selected_);
  }

  void color_channels_compose_independently ()
  {
    auto foreground = action ("text", PolicyActionKind::Foreground);
    foreground.color_ = Qt::white;
    auto background = action ("fill", PolicyActionKind::Background);
    background.color_ = Qt::blue;
    auto override = action ("fill", PolicyActionKind::Background);
    override.color_ = Qt::red;
    PolicySet policies {{rule ("style", {foreground, background}), rule ("urgent", {override}, 1)}};
    auto plan = policies.evaluate (context_for_message ("CQ K1ABC"));
    QCOMPARE (plan.decisions_.size (), 2);
    QCOMPARE (plan.decisions_.at (0).action_.color_, QColor {Qt::red});
    QCOMPARE (plan.decisions_.at (1).action_.color_, QColor {Qt::white});
  }

  void candidate_scope_retains_identity_and_decode_actions_coalesce ()
  {
    auto candidate_action = action ("station", PolicyActionKind::Notify, "roster");
    candidate_action.scope_ = ActionScope::Candidate;
    auto policy = rule ("calls", {candidate_action, action ("line", PolicyActionKind::Notify, "audio")});
    policy.definition_.mode_ = PatternMode::Structured;
    Condition condition;
    condition.field_ = Field::Callsign;
    condition.operator_ = Operator::StartsWith;
    condition.values_ = QStringList {"K"};
    policy.definition_.conditions_ << condition;
    DecodeContext context;
    context.message_ = "K1ABC K2DEF";
    for (auto call : QStringList {"K1ABC", "K2DEF"})
      {
        CallCandidate candidate;
        candidate.callsign_ = call;
        candidate.full_callsign_ = call;
        context.calls_ << candidate;
      }
    auto plan = PolicySet {{policy}}.evaluate (context);
    QCOMPARE (plan.decisions_.size (), 3);
    QCOMPARE (plan.decisions_.at (0).station_, QString {"K1ABC"});
    QCOMPARE (plan.decisions_.at (1).station_, QString {"K2DEF"});
    QCOMPARE (plan.decisions_.at (2).candidate_index_, -1);
    QCOMPARE (plan.decisions_.at (0).match_.candidate_index_, 0);
    QCOMPARE (plan.decisions_.at (1).match_.candidate_index_, 1);
  }

  void candidate_actions_require_bound_station_predicates ()
  {
    auto candidate_action = action ("station", PolicyActionKind::Notify);
    candidate_action.scope_ = ActionScope::Candidate;
    PolicySet context_only {{rule ("text", {candidate_action})}};
    QVERIFY (!context_only.valid ());
    auto plan = context_only.evaluate (context_for_message ("CQ"));
    QVERIFY (!plan.valid ());
    QVERIFY (plan.decisions_.isEmpty ());

    auto missing = rule ("missing", {candidate_action});
    missing.definition_.mode_ = PatternMode::Structured;
    Condition condition;
    condition.field_ = Field::Callsign;
    condition.operator_ = Operator::IsMissing;
    missing.definition_.conditions_ << condition;
    PolicySet policies {{missing}};
    QVERIFY (policies.valid ());
    plan = policies.evaluate (DecodeContext {});
    QVERIFY (!plan.valid ());
    QVERIFY (plan.proposals_.isEmpty ());
    QVERIFY (plan.decisions_.isEmpty ());
  }

  void nested_rule_can_hide_and_report_without_stateful_evaluation ()
  {
    auto predicate = [] (Field field, QString value) {
      Expression expression;
      expression.kind_ = Expression::Kind::Predicate;
      expression.condition_.field_ = field;
      expression.condition_.operator_ = Operator::EqualsAny;
      expression.condition_.values_ = QStringList {value};
      return expression;
    };
    Expression modes;
    modes.kind_ = Expression::Kind::Any;
    modes.children_ << predicate (Field::Mode, "FT8") << predicate (Field::Mode, "FT4");
    Expression root;
    root.kind_ = Expression::Kind::All;
    root.children_ << predicate (Field::Band, "6m") << modes;
    auto wanted = rule ("activity", {action ("hide", PolicyActionKind::SuppressVisibility),
                                     action ("report", PolicyActionKind::AllowReporting, "psk")});
    wanted.definition_.expression_ = root;
    PolicySet policies {{wanted}};
    QVERIFY (policies.valid ());
    DecodeContext context;
    context.band_ = "6m";
    context.mode_ = "FT8";
    auto first = policies.evaluate (context);
    auto second = policies.evaluate (context);
    QCOMPARE (first.decisions_.size (), 2);
    QCOMPARE (second.decisions_.size (), first.decisions_.size ());
    for (int i = 0; i < first.decisions_.size (); ++i)
      {
        QVERIFY (first.decisions_.at (i).action_ == second.decisions_.at (i).action_);
        QCOMPARE (first.decisions_.at (i).match_.rule_id_, second.decisions_.at (i).match_.rule_id_);
      }
    QCOMPARE (first.decisions_.at (0).action_.kind_, PolicyActionKind::SuppressVisibility);
    QCOMPARE (first.decisions_.at (1).action_.kind_, PolicyActionKind::AllowReporting);
    context.mode_ = "JT65";
    QVERIFY (policies.evaluate (context).decisions_.isEmpty ());
    context.mode_.clear ();
    QVERIFY (policies.evaluate (context).decisions_.isEmpty ());
  }

  void resource_limits_reject_before_producing_actions ()
  {
    auto basic = rule ("basic", {action ("alert", PolicyActionKind::Notify)});
    auto excessive = basic;
    while (excessive.actions_.size () <= PolicySet::maximum_actions_per_rule)
      excessive.actions_ << action (QString::number (excessive.actions_.size ()), PolicyActionKind::Notify);
    PolicySet many_actions {{excessive}};
    QVERIFY (!many_actions.valid ());
    QList<PolicyRule> rules;
    for (int i = 0; i <= PolicySet::maximum_rules; ++i)
      rules << rule (QString::number (i), basic.actions_);
    QVERIFY (!PolicySet {rules}.valid ());
    DecodeContext context;
    context.message_ = "CQ";
    for (int i = 0; i <= PolicySet::maximum_candidates; ++i) context.calls_ << CallCandidate {};
    auto plan = PolicySet {{basic}}.evaluate (context);
    QVERIFY (!plan.valid ());
    QVERIFY (plan.decisions_.isEmpty ());
  }

  void malformed_policy_never_partially_acts ()
  {
    auto good = rule ("good", {action ("alert", PolicyActionKind::Notify)});
    auto bad = rule ("bad", {action ("", PolicyActionKind::Notify)});
    for (int scenario = 0; scenario < 6; ++scenario)
      {
        auto invalid = bad;
        if (scenario == 1) invalid = good;
        if (scenario == 2) invalid.actions_.first () = action ("bad", static_cast<PolicyActionKind> (999));
        if (scenario == 3) invalid.actions_.first () = action ("bad", PolicyActionKind::Notify, "");
        if (scenario == 4) invalid.actions_.first () = action ("bad", PolicyActionKind::Foreground);
        if (scenario == 5)
          {
            invalid.actions_.first () = action ("same", PolicyActionKind::Notify);
            invalid.actions_ << invalid.actions_.first ();
          }
        PolicySet policies {{good, invalid}};
        QVERIFY (!policies.valid ());
        auto plan = policies.evaluate (context_for_message ("CQ K1ABC"));
        QVERIFY (!plan.valid ());
        QVERIFY (plan.proposals_.isEmpty ());
        QVERIFY (plan.decisions_.isEmpty ());
      }
  }

  void nonmatching_and_disabled_rules_have_no_effects ()
  {
    auto disabled = rule ("disabled", {action ("alert", PolicyActionKind::Notify)});
    disabled.definition_.enabled_ = false;
    auto unmatched = rule ("unmatched", {action ("alert", PolicyActionKind::Notify)});
    unmatched.definition_.pattern_ = "W9XYZ";
    auto plan = PolicySet {{disabled, unmatched}}.evaluate (context_for_message ("CQ K1ABC"));
    QVERIFY (plan.valid ());
    QVERIFY (plan.decisions_.isEmpty ());
  }

  void editor_effects_resolve_row_and_sender_channels_independently ()
  {
    QColor const row_bg {"#224466"};
    QColor const row_bg_low {"#664422"};
    QColor const row_fg {"#f5f5f5"};
    QColor const sender_bg {"#ffd76b"};
    QColor const sender_fg {"#112233"};
    auto high = rule ("high", {
      {"rbg", PolicyActionKind::Background, ActionScope::Decode, "row", row_bg},
      {"sfg", PolicyActionKind::Foreground, ActionScope::Decode, "sender", sender_fg},
    }, 10);
    auto low = rule ("low", {
      {"rbg2", PolicyActionKind::Background, ActionScope::Decode, "row", row_bg_low},
      {"rfg", PolicyActionKind::Foreground, ActionScope::Decode, "row", row_fg},
      {"sbg", PolicyActionKind::Background, ActionScope::Decode, "sender", sender_bg},
    }, 5);
    auto const plan = evaluate_editor_rules (PolicySet {{high, low}}, context_for_message ("CQ K1ABC"));
    QVERIFY (plan.valid ());
    auto const effects = editor_rule_effects (plan);
    QCOMPARE (effects.row_background, row_bg);
    QCOMPARE (effects.row_foreground, row_fg);
    QCOMPARE (effects.sender_background, sender_bg);
    QCOMPARE (effects.sender_foreground, sender_fg);
  }
};

QTEST_GUILESS_MAIN (TestDecodeRuleActions)
#include "test_decode_rule_actions.moc"
