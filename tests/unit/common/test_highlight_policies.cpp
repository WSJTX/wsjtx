#include <QtTest>

#include <optional>

#include "HighlightPolicies.hpp"

class TestHighlightPolicies
  : public QObject
{
  Q_OBJECT

private:
  static DecodeRules::DecodeContext context_for (QString const& call)
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ " + call;
    DecodeRules::CallCandidate candidate;
    candidate.full_callsign_ = call;
    candidate.callsign_ = call;
    candidate.is_target_ = true;
    candidate.call_start_ = 3;
    candidate.call_length_ = call.size ();
    context.calls_ << candidate;
    return context;
  }

  using Field = DecodeRules::Field;

  static std::optional<Field> highlighted_field (HighlightPolicies::WorkedStatusOptions const& options,
                                                 DecodeRules::DecodeContext const& context)
  {
    auto const matches = HighlightPolicies::WorkedStatusHighlighter {}.evaluate (options, context);
    if (matches.isEmpty ()) return std::nullopt;
    return matches.first ().field_;
  }

private Q_SLOTS:
  void worked_before_rule_returns_worked_before ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.worked_before_ = true;
    auto context = context_for ("K1ABC");
    context.worked_before_ = [] (QString const&, QString const&) { return true; };
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::WorkedBefore});
  }

  void today_and_ignored_return_the_matching_status ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.worked_today_ = true;
    options.ignored_ = true;
    auto context = context_for ("K1ABC");
    context.worked_today_ = [] (QString const&) { return false; };
    context.ignored_ = [] (QString const&) { return true; };
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::Ignored});
    context.worked_today_ = [] (QString const&) { return true; };
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::WorkedToday});
  }

  void false_and_missing_statuses_do_not_highlight ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.worked_before_ = true;
    options.worked_today_ = true;
    options.ignored_ = true;
    auto context = context_for ("K1ABC");
    QVERIFY (!highlighted_field (options, context).has_value ());
    context.worked_before_ = [] (QString const&, QString const&) { return false; };
    context.worked_today_ = [] (QString const&) { return false; };
    context.ignored_ = [] (QString const&) { return false; };
    QVERIFY (!highlighted_field (options, context).has_value ());
  }

  void territory_rules_use_country_name ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.territory1_ = "United States";
    auto context = context_for ("K1ABC");
    context.country_name_ = [] (QString const&) { return QString {"United States"}; };
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::CountryName});
  }

  void bypass_and_empty_territories_are_ignored ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.bypass_ = true;
    options.territory1_ = "Canada";
    auto context = context_for ("VE3ABC");
    context.country_name_ = [] (QString const&) { return QString {"Canada"}; };
    QVERIFY (!highlighted_field (options, context).has_value ());
    options.bypass_ = false;
    options.territory1_.clear ();
    QVERIFY (!highlighted_field (options, context).has_value ());
    options.territory2_ = "Canada";
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::CountryName});
    options.territory2_ = "canada";
    QCOMPARE (highlighted_field (options, context), std::optional<Field> {Field::CountryName});
  }

  void territory_text_preserves_literal_matching_and_other_highlights ()
  {
    for (auto const& territory : QStringList {QString (4097, 'x'), " ", " United", "States ", "United States", "United.*", "[States]", "\\E"})
      {
        HighlightPolicies::WorkedStatusOptions options;
        options.territory1_ = territory;
        QString const country {"United States"};
        auto context = context_for ("K1ABC");
        context.country_name_ = [country] (QString const&) { return country; };
        QCOMPARE (highlighted_field (options, context).has_value (), country.contains (territory));

        options.ignored_ = true;
        context.ignored_ = [] (QString const&) { return true; };
        auto const highlights = HighlightPolicies::WorkedStatusHighlighter {}.evaluate (options, context);
        QCOMPARE (highlights.size (), country.contains (territory) ? 2 : 1);
        QCOMPARE (highlights.first ().field_, Field::Ignored);
      }
  }

  void territory_highlight_follows_status_and_accepts_long_literals ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.ignored_ = true;
    options.territory1_ = QString (4097, 'x');
    auto context = context_for ("K1ABC");
    context.ignored_ = [] (QString const&) { return true; };
    context.country_name_ = [&options] (QString const&) { return options.territory1_; };
    auto const matches = HighlightPolicies::WorkedStatusHighlighter {}.evaluate (options, context);
    QCOMPARE (matches.size (), 2);
    QCOMPARE (matches.first ().field_, Field::Ignored);
    QCOMPARE (matches.last ().field_, Field::CountryName);
  }

  void later_rules_override_earlier_highlights ()
  {
    HighlightPolicies::WorkedStatusOptions options;
    options.worked_before_ = true;
    options.ignored_ = true;
    auto context = context_for ("K1ABC");
    context.worked_before_ = [] (QString const&, QString const&) { return true; };
    context.ignored_ = [] (QString const&) { return true; };
    auto const highlights = HighlightPolicies::WorkedStatusHighlighter {}.evaluate (options, context);
    QCOMPARE (highlights.size (), 2);
    QCOMPARE (highlights.at (0).field_, Field::WorkedBefore);
    QCOMPARE (highlights.at (1).field_, Field::Ignored);
  }
};

QTEST_GUILESS_MAIN (TestHighlightPolicies);

#include "test_highlight_policies.moc"
