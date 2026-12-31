#include "DecodeRuleActions.hpp"

#include <QSet>
#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace
{
  int channel (DecodeRules::PolicyActionKind kind)
  {
    using Kind = DecodeRules::PolicyActionKind;
    switch (kind)
      {
      case Kind::AllowVisibility:
      case Kind::SuppressVisibility: return 0;
      case Kind::AllowReporting:
      case Kind::SuppressReporting: return 1;
      case Kind::Notify: return 2;
      case Kind::Foreground: return 3;
      case Kind::Background: return 4;
      case Kind::MarkWanted: return 5;
      }
    return -1;
  }

  bool has_candidate_predicate (DecodeRules::RuleDefinition const& rule)
  {
    if (rule.expression_.kind_ == DecodeRules::Expression::Kind::Unset)
      return rule.conditions_.size () <= 512 && std::any_of (rule.conditions_.cbegin (), rule.conditions_.cend (), [] (DecodeRules::Condition const& condition) {
        return DecodeRules::is_call_field (condition.field_);
      });
    QList<DecodeRules::Expression const *> pending {&rule.expression_};
    int visited = 0;
    while (!pending.isEmpty () && ++visited <= 512)
      {
        auto const node = pending.takeLast ();
        if (node->kind_ == DecodeRules::Expression::Kind::Predicate && DecodeRules::is_call_field (node->condition_.field_)) return true;
        if (node->children_.size () > 512 - visited - pending.size ()) return false;
        for (auto const& child : node->children_) pending << &child;
      }
    return false;
  }

  using DecisionKey = std::tuple<int, QString, int, int, QString, QString>;

  DecisionKey decision_key (DecodeRules::ActionProposal const& proposal)
  {
    auto const notification = proposal.action_.kind_ == DecodeRules::PolicyActionKind::Notify;
    auto const wanted = proposal.action_.kind_ == DecodeRules::PolicyActionKind::MarkWanted;
    return std::make_tuple (channel (proposal.action_.kind_), proposal.action_.target_,
                            static_cast<int> (proposal.action_.scope_), proposal.candidate_index_,
                            notification || wanted ? proposal.match_.rule_id_ : QString {},
                            notification ? proposal.action_.id_ : QString {});
  }

}

namespace DecodeRules
{
  bool operator == (AnnotationDefinition const& lhs, AnnotationDefinition const& rhs)
  {
    return lhs.category_ == rhs.category_ && lhs.query_ == rhs.query_;
  }

  bool operator == (PolicyAction const& lhs, PolicyAction const& rhs)
  {
    return lhs.id_ == rhs.id_ && lhs.kind_ == rhs.kind_ && lhs.scope_ == rhs.scope_
      && lhs.target_ == rhs.target_ && lhs.color_ == rhs.color_
      && lhs.cooldown_seconds_ == rhs.cooldown_seconds_ && lhs.cooldown_group_ == rhs.cooldown_group_;
  }

  bool operator == (PolicyRule const& lhs, PolicyRule const& rhs)
  {
    return lhs.definition_ == rhs.definition_ && lhs.priority_ == rhs.priority_ && lhs.actions_ == rhs.actions_
      && lhs.annotations_ == rhs.annotations_;
  }

  PolicySet::PolicySet (QList<PolicyRule> const& rules)
    : rules_ {rules}
  {
    if (rules_.size () > maximum_rules)
      {errors_ << QStringLiteral ("Policy rule count exceeds its limit."); return;}
    RuleDefinitions definitions;
    QSet<QString> ids;
    for (auto const& rule : rules_)
      {
        auto const& id = rule.definition_.id_;
        if (id.trimmed ().isEmpty () || ids.contains (id))
          errors_ << QStringLiteral ("Policy rule IDs must be nonempty and unique: %1").arg (id);
        ids.insert (id);
        if (rule.actions_.isEmpty () && rule.annotations_.isEmpty ()) errors_ << QStringLiteral ("Policy rule %1 has no actions or annotations.").arg (id);
        if (rule.actions_.size () + rule.annotations_.size () > maximum_actions_per_rule)
          {errors_ << QStringLiteral ("Policy action count exceeds its limit."); continue;}
        auto const candidate_predicate = has_candidate_predicate (rule.definition_);
        for (auto const& annotation : rule.annotations_)
          {
            QString error;
            if (!candidate_predicate)
              errors_ << QStringLiteral ("Annotation in rule %1 requires a candidate predicate.").arg (id);
            if (static_cast<unsigned> (annotation.category_) > static_cast<unsigned> (AnnotationCategory::UserWanted))
              errors_ << QStringLiteral ("Rule %1 has an unsupported annotation category.").arg (id);
            if (!validate_history_query (annotation.query_, &error)) errors_ << error;
          }
        QSet<QString> action_ids;
        for (auto const& action : rule.actions_)
          {
            if (action.id_.trimmed ().isEmpty () || action_ids.contains (action.id_))
              errors_ << QStringLiteral ("Action IDs must be nonempty and unique within rule %1.").arg (id);
            action_ids.insert (action.id_);
            if (channel (action.kind_) < 0)
              errors_ << QStringLiteral ("Rule %1 has an unsupported action.").arg (id);
            if (action.scope_ != ActionScope::Decode && action.scope_ != ActionScope::Candidate)
              errors_ << QStringLiteral ("Rule %1 has an unsupported action scope.").arg (id);
            if (action.scope_ == ActionScope::Candidate && !candidate_predicate)
              errors_ << QStringLiteral ("Candidate action in rule %1 requires a candidate predicate.").arg (id);
            if (action.target_.trimmed ().isEmpty ())
              errors_ << QStringLiteral ("Rule %1 has an empty action target.").arg (id);
            if (action.kind_ == PolicyActionKind::MarkWanted
                && (action.scope_ != ActionScope::Decode || action.target_ != QLatin1String {"call-roster"}))
              errors_ << QStringLiteral ("Rule %1 must mark Wanted for the Call Roster.").arg (id);
            if (action.cooldown_seconds_ < 0 || action.cooldown_seconds_ > AlertCooldown::maximum_seconds
                || static_cast<unsigned> (action.cooldown_group_) > static_cast<unsigned> (AlertGroup::DXCC)
                || (action.cooldown_seconds_ && action.kind_ != PolicyActionKind::Notify)
                || (!action.cooldown_seconds_ && action.cooldown_group_ != AlertGroup::Sender))
              errors_ << QStringLiteral ("Rule %1 has an invalid alert cooldown.").arg (id);
            bool const is_color = action.kind_ == PolicyActionKind::Foreground || action.kind_ == PolicyActionKind::Background;
            if (is_color != action.color_.isValid ())
              errors_ << QStringLiteral ("Rule %1 must supply a color only for a color action.").arg (id);
          }
        if (rule.definition_.enabled_ && !rule.annotations_.isEmpty ()) annotation_rules_.insert (definitions.size ());
        definitions << rule.definition_;
      }
    matcher_ = RuleSet {definitions};
    errors_ << matcher_.errors ();
  }

  ActionPlan PolicySet::evaluate (DecodeContext const& context, bool explain) const
  {
    ActionPlan plan;
    plan.errors_ = errors_;
    if (!valid ()) return plan;
    if (context.calls_.size () > maximum_candidates)
      {plan.errors_ << QStringLiteral ("Decode candidate count exceeds its limit."); return plan;}
    EvaluationOptions evaluation_options;
    evaluation_options.include_diagnostics_ = explain;
    evaluation_options.maximum_explanations_ = maximum_annotation_explanations;
    evaluation_options.evidence_rules_ = annotation_rules_;
    RuleSet::Candidates candidates {context};
    plan.evaluation_ = matcher_.evaluate (candidates, evaluation_options);
    if (!plan.evaluation_.errors_.isEmpty ())
      {plan.errors_ << plan.evaluation_.errors_; return plan;}
    using EvidenceKey = std::pair<int, int>;
    std::map<EvidenceKey, QList<Explanation const *>> evidence_by_match;
    for (auto const& evidence : plan.evaluation_.matched_evidence_)
      evidence_by_match[{evidence.rule_index_, evidence.candidate_index_}] << &evidence;
    using AnnotationKey = std::tuple<AnnotationCategory, QString, QString, QString>;
    std::map<AnnotationKey, int> annotation_indexes;
    std::set<std::pair<int, int>> source_rules;
    std::set<std::tuple<int, int, int>> evidence_contributors;
    int contribution_count = 0;
    int annotation_explanation_count = 0;
    auto fail = [&] (QString const& error) {
      plan.errors_ << error;
      plan.proposals_.clear ();
      plan.annotations_.clear ();
      plan.decisions_.clear ();
    };
    auto reserve_contribution = [&] {
      if (contribution_count >= maximum_proposals)
        {
          fail (QStringLiteral ("Action and annotation proposal count exceeds its limit."));
          return false;
        }
      ++contribution_count;
      return true;
    };
    for (auto const& match : plan.evaluation_.matches_)
      {
        if (match.rule_index_ < 0 || match.rule_index_ >= rules_.size ()) continue;
        auto const& rule = rules_.at (match.rule_index_);
        for (auto const& definition : rule.annotations_)
          {
            if (!reserve_contribution ()) return plan;
            if (match.candidate_index_ < 0 || match.candidate_index_ >= context.calls_.size ())
              {
                fail (QStringLiteral ("Annotation in rule %1 has no bound station.").arg (match.rule_id_));
                return plan;
              }
            HistoryQuery resolved;
            if (!resolve_history_query (definition.query_, context, &resolved)) continue;
            auto const& candidate = context.calls_.at (match.candidate_index_);
            auto const subject = candidates.subject (match.candidate_index_, resolved);
            if (subject.isEmpty ()) continue;
            auto const station = candidate.full_callsign_.isEmpty () ? candidate.callsign_ : candidate.full_callsign_;
            auto const key = std::make_tuple (definition.category_, station, subject, history_query_key (resolved));
            auto const indexed = annotation_indexes.emplace (key, plan.annotations_.size ());
            auto const annotation_index = indexed.first->second;
            if (indexed.second)
              {
                SemanticAnnotation annotation;
                annotation.category_ = definition.category_;
                annotation.candidate_index_ = match.candidate_index_;
                annotation.station_ = station;
                annotation.subject_ = subject;
                annotation.scope_ = resolved;
                plan.annotations_ << annotation;
              }
            auto& annotation = plan.annotations_[annotation_index];
            if (source_rules.emplace (annotation_index, match.rule_index_).second)
              annotation.source_rules_ << match.rule_id_;
            auto const evidence = evidence_by_match.find ({match.rule_index_, match.candidate_index_});
            if (evidence != evidence_by_match.end ()
                && evidence_contributors.emplace (annotation_index, match.rule_index_, match.candidate_index_).second)
              {
                if (evidence->second.size () > maximum_annotation_explanations - annotation_explanation_count)
                  {
                    fail (QStringLiteral ("Annotation explanation count exceeds its limit."));
                    return plan;
                  }
                annotation_explanation_count += evidence->second.size ();
                for (auto item : evidence->second) annotation.explanations_ << *item;
              }
          }
        for (int action_index = 0; action_index < rule.actions_.size (); ++action_index)
          {
            if (!reserve_contribution ()) return plan;
            auto const& action = rule.actions_.at (action_index);
            ActionProposal proposal;
            proposal.match_ = match;
            proposal.action_ = action;
            proposal.priority_ = rule.priority_;
            proposal.action_index_ = action_index;
            if (action.scope_ == ActionScope::Candidate)
              {
                if (match.candidate_index_ < 0 || match.candidate_index_ >= context.calls_.size ())
                  {
                    fail (QStringLiteral ("Candidate action %1 in rule %2 has no bound station.").arg (action.id_, match.rule_id_));
                    return plan;
                  }
                proposal.candidate_index_ = match.candidate_index_;
                auto const& candidate = context.calls_.at (match.candidate_index_);
                proposal.station_ = candidate.full_callsign_.isEmpty () ? candidate.callsign_ : candidate.full_callsign_;
              }
            plan.proposals_ << proposal;
          }
      }
    QList<int> order;
    for (int i = 0; i < plan.proposals_.size (); ++i) order << i;
    std::stable_sort (order.begin (), order.end (), [&plan] (int lhs, int rhs) {
      auto const& left = plan.proposals_.at (lhs);
      auto const& right = plan.proposals_.at (rhs);
      if (left.priority_ != right.priority_) return left.priority_ > right.priority_;
      if (left.match_.rule_index_ != right.match_.rule_index_) return left.match_.rule_index_ < right.match_.rule_index_;
      return left.action_index_ < right.action_index_;
    });
    std::set<DecisionKey> selected;
    for (auto index : order)
      {
        auto& proposal = plan.proposals_[index];
        if (!selected.insert (decision_key (proposal)).second) continue;
        proposal.selected_ = true;
        if (proposal.action_.kind_ == PolicyActionKind::MarkWanted
            || proposal.action_.kind_ == PolicyActionKind::SuppressVisibility)
          proposal.rule_name_ = rules_.at (proposal.match_.rule_index_).definition_.name_.trimmed ();
        plan.decisions_ << proposal;
      }
    return plan;
  }

  AlertCooldown::AlertCooldown (std::function<Clock::time_point ()> now)
    : now_ {std::move (now)}
  {
  }

  AlertCooldown::State AlertCooldown::state (std::optional<Key> const& key, int seconds) const
  {
    if (!key) return State::Ready;
    auto const found = alerts_.find (*key);
    if (found == alerts_.end ()) return State::Ready;
    if (found->second.pending) return State::Pending;
    return now_ () - *found->second.accepted < std::chrono::seconds {seconds} ? State::CoolingDown : State::Ready;
  }

  bool AlertCooldown::begin (std::optional<Key> const& key, int seconds)
  {
    if (!key) return true;
    if (state (key, seconds) != State::Ready) return false;
    auto const now = now_ ();
    if (now >= prune_after_)
      {
        // A duration edit can make an earlier accepted sound relevant again.
        for (auto it = alerts_.begin (); it != alerts_.end ();)
          {
            if (!it->second.pending && now - *it->second.accepted >= std::chrono::seconds {maximum_seconds})
              it = alerts_.erase (it);
            else ++it;
          }
        prune_after_ = now + std::chrono::minutes {1};
      }
    alerts_[*key].pending = true;
    return true;
  }

  void AlertCooldown::finish (std::optional<Key> const& key, bool accepted)
  {
    if (!key) return;
    auto const found = alerts_.find (*key);
    if (found == alerts_.end () || !found->second.pending) return;
    found->second.pending = false;
    if (accepted) found->second.accepted = now_ ();
    else if (!found->second.accepted) alerts_.erase (found);
  }

  std::optional<AlertCooldown::Key> alert_cooldown_key (EditorRuleEffects const& effects, DecodeContext const& context)
  {
    if (!effects.cooldown_seconds || effects.alert_rule_id.isEmpty () || context.playback_
        || context.band_.isEmpty () || context.mode_.isEmpty ()) return std::nullopt;
    auto const sender = std::find_if (context.calls_.cbegin (), context.calls_.cend (), [] (auto const& call) {return call.is_target_;});
    if (sender == context.calls_.cend ()) return std::nullopt;
    QString group;
    switch (effects.cooldown_group)
      {
      case AlertGroup::Sender:
        group = sender->full_callsign_.toUpper ();
        break;
      case AlertGroup::Grid:
        if (sender->provenance_.value (Field::Grid).source_ == FactSource::Decode) group = sender->grid_.toUpper ();
        break;
      case AlertGroup::DXCC:
        {
          auto station = *sender;
          if (!station.dxcc_identity_.valid () && context.geography_) context.geography_ (station);
          if (station.dxcc_identity_.valid () && station.dxcc_identity_.namespace_ == EntityKey::Namespace::CTYPrimaryPrefix)
            group = station.dxcc_identity_.key ();
          break;
        }
      }
    if (group.isEmpty ()) return std::nullopt;
    return AlertCooldown::Key {effects.alert_rule_id, effects.cooldown_group, group, context.band_.toUpper (), context.mode_.toUpper ()};
  }

  ActionPlan evaluate_editor_rules (PolicySet const& policy, DecodeContext const& context, bool explain)
  {
    if (context.calls_.isEmpty () || (context.calls_.size () == 1 && context.calls_.front ().is_target_))
      return policy.evaluate (context, explain);

    auto sender_context = context;
    sender_context.calls_.clear ();
    auto const sender = std::find_if (context.calls_.cbegin (), context.calls_.cend (), [] (CallCandidate const& call) {
      return call.is_target_;
    });
    if (sender != context.calls_.cend ()) sender_context.calls_ << *sender;
    return policy.evaluate (sender_context, explain);
  }

  EditorRuleEffects editor_rule_effects (ActionPlan const& plan)
  {
    EditorRuleEffects effects;
    if (!plan.valid ()) return effects;
    for (auto const& decision : plan.decisions_)
      {
        auto const& action = decision.action_;
        if (action.scope_ != ActionScope::Decode) continue;
        switch (action.kind_)
          {
          case PolicyActionKind::SuppressVisibility:
            if (action.target_ == QStringLiteral ("band-activity"))
              {
                effects.hide = true;
                if (effects.hide_rule_name.isEmpty ())
                  effects.hide_rule_name = decision.rule_name_.isEmpty () ? decision.match_.rule_id_ : decision.rule_name_;
              }
            break;
          case PolicyActionKind::Background:
            if (action.target_ == QStringLiteral ("row")) effects.row_background = action.color_;
            else if (action.target_ == QStringLiteral ("sender")) effects.sender_background = action.color_;
            break;
          case PolicyActionKind::Foreground:
            if (action.target_ == QStringLiteral ("row")) effects.row_foreground = action.color_;
            else if (action.target_ == QStringLiteral ("sender")) effects.sender_foreground = action.color_;
            break;
          case PolicyActionKind::Notify:
            if (effects.alert.isEmpty () && (action.target_ == QStringLiteral ("Wanted") || action.target_ == QStringLiteral ("DXcall")))
              {
                effects.alert = action.target_;
                effects.alert_rule_id = decision.match_.rule_id_;
                effects.cooldown_seconds = action.cooldown_seconds_;
                effects.cooldown_group = action.cooldown_group_;
              }
            break;
          case PolicyActionKind::MarkWanted:
            effects.wanted_rule_names << (decision.rule_name_.isEmpty () ? decision.match_.rule_id_ : decision.rule_name_);
            break;
          default: break;
          }
      }
    effects.wanted_rule_names.removeDuplicates ();
    return effects;
  }
}
