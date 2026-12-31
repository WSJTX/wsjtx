#include "HighlightPolicies.hpp"

#include <QObject>

namespace
{
  DecodeRules::RuleDefinition positive_rule (QString const& name, DecodeRules::Field field)
  {
    DecodeRules::RuleDefinition rule;
    rule.name_ = name;
    rule.id_ = QStringLiteral ("legacy.highlight.%1").arg (static_cast<int> (field));
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition condition;
    condition.field_ = field;
    condition.operator_ = DecodeRules::Operator::EqualsAny;
    condition.values_ << QStringLiteral ("true");
    condition.role_ = DecodeRules::CallRole::Target;
    rule.conditions_ << condition;
    return rule;
  }
}

namespace HighlightPolicies
{
  QList<WorkedStatusMatch> WorkedStatusHighlighter::evaluate (
      WorkedStatusOptions const& options, DecodeRules::DecodeContext const& context)
  {
    DecodeRules::RuleDefinitions definitions;
    if (options.worked_before_)
      definitions << positive_rule (QObject::tr ("Worked before"), DecodeRules::Field::WorkedBefore);
    if (options.worked_today_)
      definitions << positive_rule (QObject::tr ("Worked today"), DecodeRules::Field::WorkedToday);
    if (options.ignored_)
      definitions << positive_rule (QObject::tr ("Ignored"), DecodeRules::Field::Ignored);
    if (definitions != definitions_)
      {
        definitions_ = definitions;
        matcher_ = DecodeRules::RuleSet {definitions};
      }
    QList<WorkedStatusMatch> highlights;
    auto const evaluation = matcher_.evaluate (context, false);
    for (auto const& match : evaluation.matches_)
      {
        auto callsign = context.calls_.at (match.candidate_index_).full_callsign_;
        callsign.remove (QChar {'<'}).remove (QChar {'>'});
        if (!callsign.isEmpty ())
          highlights << WorkedStatusMatch {callsign, definitions.at (match.rule_index_).conditions_.first ().field_};
      }
    if (options.bypass_ || !context.country_name_) return highlights;

    QStringList territories {options.territory1_, options.territory2_, options.territory3_, options.territory4_};
    territories.removeAll (QString {});
    if (territories.isEmpty ()) return highlights;
    for (auto const& candidate : context.calls_)
      {
        if (!candidate.is_target_) continue;
        auto const country = context.country_name_ (candidate.full_callsign_);
        for (auto const& territory : territories)
          if (country.contains (territory, Qt::CaseInsensitive))
            {
              highlights << WorkedStatusMatch {candidate.full_callsign_, DecodeRules::Field::CountryName};
              break;
            }
      }
    return highlights;
  }
}
