#ifndef DECODE_RULE_ACTIONS_HPP_
#define DECODE_RULE_ACTIONS_HPP_

#include "DecodeRules.hpp"

namespace DecodeRules
{
  enum class PolicyActionKind
  {
    AllowVisibility, SuppressVisibility,
    AllowReporting, SuppressReporting,
    Notify, Foreground, Background,
  };

  // Decode actions occur once per matched rule, even if several candidates match.
  // Candidate actions require a candidate predicate and a bound candidate match.
  enum class ActionScope { Decode, Candidate };

  enum class AnnotationCategory { NeededEntity, WorkedButUnconfirmed, WantedSubdivision, UserWanted };

  struct AnnotationDefinition final
  {
    AnnotationCategory category_ {AnnotationCategory::UserWanted};
    HistoryQuery query_;
  };

  bool operator == (AnnotationDefinition const&, AnnotationDefinition const&);

  struct PolicyAction final
  {
    QString id_;
    PolicyActionKind kind_ {PolicyActionKind::Notify};
    ActionScope scope_ {ActionScope::Decode};
    QString target_;
    QColor color_;
  };

  struct PolicyRule final
  {
    RuleDefinition definition_;
    int priority_ {0};
    QList<PolicyAction> actions_;
    QList<AnnotationDefinition> annotations_;
  };

  bool operator == (PolicyAction const&, PolicyAction const&);
  bool operator == (PolicyRule const&, PolicyRule const&);

  struct ActionProposal final
  {
    RuleMatch match_;
    PolicyAction action_;
    int priority_ {0};
    int action_index_ {-1};
    int candidate_index_ {-1};
    QString station_;
    bool selected_ {false};
  };

  // Semantic reasons are additive and carry no presentation or dispatch state.
  struct SemanticAnnotation final
  {
    AnnotationCategory category_ {AnnotationCategory::UserWanted};
    int candidate_index_ {-1};
    QString station_;
    QString subject_;
    HistoryQuery scope_;
    QStringList source_rules_;
    QList<Explanation> explanations_;
  };

  struct ActionPlan final
  {
    Evaluation evaluation_;
    QList<ActionProposal> proposals_;
    QList<ActionProposal> decisions_;
    QList<SemanticAnnotation> annotations_;
    QStringList errors_;
    bool valid () const {return errors_.isEmpty ();}
  };

  // Higher priority wins; ties use the first declared rule and action.
  // Targets and candidate scopes resolve independently in each channel.
  class PolicySet final
  {
  public:
    static constexpr int maximum_rules = 1024;
    static constexpr int maximum_actions_per_rule = 32;
    static constexpr int maximum_candidates = 64;
    // Count matching annotation contributions as well as action proposals.
    static constexpr int maximum_proposals = 65536;
    static constexpr int maximum_annotation_explanations = 65536;

    explicit PolicySet (QList<PolicyRule> const&);
    bool valid () const {return errors_.isEmpty ();}
    QStringList errors () const {return errors_;}
    ActionPlan evaluate (DecodeContext const&, bool explain = true) const;

  private:
    QList<PolicyRule> rules_;
    QSet<int> annotation_rules_;
    RuleSet matcher_;
    QStringList errors_;
  };
}

#endif
