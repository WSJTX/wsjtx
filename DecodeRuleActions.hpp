#ifndef DECODE_RULE_ACTIONS_HPP_
#define DECODE_RULE_ACTIONS_HPP_

#include "DecodeRules.hpp"
#include "SpecialOperatingActivity.hpp"
#include "logbook/AD1CCty.hpp"

#include <chrono>
#include <map>
#include <tuple>

namespace DecodeRules
{
  struct SampleRouting
  {
    bool filtered_before_rules {false};
    QString filter_reason;
    bool rx_frequency {false};
  };

  struct EditorSample final
  {
    struct ExampleFacts
    {
      AD1CCty::Record entity;
      std::optional<bool> worked;
    };

    QString label;
    DecodeContext context;
    QString decoded_line;
    SpecialOperatingActivity special_activity {SpecialOperatingActivity::NONE};
    bool averaged {false};
    QString my_call;
    std::optional<ExampleFacts> example {};
    QString displayed_line {};
    bool have_fspread {false};
    float fspread {0.0f};
    SampleRouting routing {};
  };

  enum class PolicyActionKind
  {
    AllowVisibility, SuppressVisibility,
    AllowReporting, SuppressReporting,
    Notify, Foreground, Background, MarkWanted,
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

  enum class AlertGroup { Sender, Grid, DXCC };

  struct PolicyAction final
  {
    QString id_;
    PolicyActionKind kind_ {PolicyActionKind::Notify};
    ActionScope scope_ {ActionScope::Decode};
    QString target_;
    QColor color_;
    int cooldown_seconds_ {0};
    AlertGroup cooldown_group_ {AlertGroup::Sender};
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
    QString rule_name_;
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

  struct EditorRuleEffects final
  {
    bool hide {false};
    QString hide_rule_name;
    QColor row_background;
    QColor row_foreground;
    QColor sender_background;
    QColor sender_foreground;
    QString alert;
    QString alert_rule_id;
    int cooldown_seconds {0};
    AlertGroup cooldown_group {AlertGroup::Sender};
    QStringList wanted_rule_names;
  };

  class AlertCooldown final
  {
  public:
    using Clock = std::chrono::steady_clock;
    using Key = std::tuple<QString, AlertGroup, QString, QString, QString>;
    enum class State { Ready, Pending, CoolingDown };

    explicit AlertCooldown (std::function<Clock::time_point ()> now = Clock::now);
    static constexpr int maximum_seconds = 86400;
    State state (std::optional<Key> const&, int seconds) const;
    bool begin (std::optional<Key> const&, int seconds);
    void finish (std::optional<Key> const&, bool accepted);

  private:
    std::function<Clock::time_point ()> now_;
    struct Entry
    {
      std::optional<Clock::time_point> accepted;
      bool pending {false};
    };
    std::map<Key, Entry> alerts_;
    Clock::time_point prune_after_ {Clock::time_point::min ()};
  };

  std::optional<AlertCooldown::Key> alert_cooldown_key (EditorRuleEffects const&, DecodeContext const&);

  ActionPlan evaluate_editor_rules (PolicySet const&, DecodeContext const&, bool explain = true);
  EditorRuleEffects editor_rule_effects (ActionPlan const&);
}

#endif
