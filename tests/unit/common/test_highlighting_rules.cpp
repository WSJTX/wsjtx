#include <QtTest>

#include "DecodeRules.hpp"

class TestHighlightingRules
  : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void watchlists_preserve_band_slots_and_use_receive_utc ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.band_ = "20m";
    context.reception_utc_ = QDateTime::fromString ("2026-12-10T23:59:00Z", Qt::ISODate);
    context.watchlists_ = {{"slots", "Mixed slots", {}, {{"K", "6m"}, {"DL", "20m"}},
                            context.reception_utc_, context.reception_utc_.addSecs (60)}};
    int lookups = 0;
    context.geography_ = [&] (CallCandidate& candidate) {
      ++lookups;
      candidate.dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, "K"};
    };
    Condition on_list;
    on_list.field_ = Field::Watchlist;
    on_list.operator_ = Operator::EqualsAny;
    on_list.values_ = QStringList {"slots"};
    RuleDefinition rule;
    rule.conditions_ = {on_list};
    RuleSet policy {{rule}};
    QVERIFY (policy.valid ());
    QVERIFY (!policy.evaluate (context).matched_);
    QCOMPARE (lookups, 1);
    context.band_ = "6m";
    QVERIFY (policy.evaluate (context).matched_);
    context.band_ = "20m";
    context.watchlists_[0].senders_ << SenderPattern {Operator::Regex, "^K[0-9]ABC$"};
    QVERIFY (policy.evaluate (context).matched_);
    QCOMPARE (lookups, 2);
    context.reception_utc_ = context.watchlists_[0].ends_;
    QVERIFY (!policy.evaluate (context).matched_);
    QCOMPARE (lookups, 2);
    context.reception_utc_ = {};
    QCOMPARE (policy.evaluate (context).explanations_.first ().outcome_, Truth::Unknown);
  }

  Q_SLOT void parsed_message_predicates_validate_booleans_and_test_direction_presence ()
  {
    using namespace DecodeRules;
    RuleDefinition rule;
    Condition condition;
    condition.operator_ = Operator::EqualsAny;
    for (auto field : {Field::CallingCQ, Field::AddressedToMe, Field::FinishingQso})
      {
        condition.field_ = field;
        condition.values_ = QStringList {"yes"};
        rule.conditions_ = {condition};
        QVERIFY (!RuleSet {{rule}}.valid ());
        condition.values_ = QStringList {"false"};
        rule.conditions_ = {condition};
        QVERIFY (RuleSet {{rule}}.valid ());
      }

    condition.field_ = Field::DirectedCQ;
    condition.values_.clear ();
    condition.operator_ = Operator::IsPresent;
    rule.conditions_ = {condition};
    RuleSet present {{rule}};
    rule.conditions_[0].operator_ = Operator::IsMissing;
    RuleSet missing {{rule}};
    DecodeContext context;
    context.calling_cq_ = true;
    QVERIFY (!present.evaluate (context).matched_);
    QVERIFY (missing.evaluate (context).matched_);
    context.cq_designator_ = "POTA";
    QVERIFY (present.evaluate (context).matched_);
    QVERIFY (!missing.evaluate (context).matched_);
  }

  Q_SLOT void grid_estimates_prefer_current_report_and_require_opt_in_fallback ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.operator_grid_ = "FN42";
    context.observation_utc_ = QDateTime::fromString ("2026-12-09T12:02:00Z", Qt::ISODate);
    auto& sender = context.calls_.front ();
    sender.recent_grid_ = "FN43";
    sender.recent_grid_provenance_ = {FactSource::RecentDecode, "receiver/earlier decode", context.observation_utc_.addSecs (-60), 4};
    Condition nearby;
    nearby.field_ = Field::Distance;
    nearby.operator_ = Operator::Range;
    nearby.has_minimum_ = nearby.has_maximum_ = true;
    nearby.minimum_ = 111;
    nearby.maximum_ = 112;
    RuleDefinition rule;
    rule.conditions_ = {nearby};
    QCOMPARE (RuleSet {{rule}}.evaluate (context).explanations_.first ().outcome_, Truth::Unknown);

    rule.conditions_[0].maximum_age_seconds_ = 60;
    auto const fallback = RuleSet {{rule}}.evaluate (context);
    QVERIFY (fallback.matched_);
    QCOMPARE (fallback.explanations_.first ().provenance_.observed_at_, sender.recent_grid_provenance_.observed_at_);
    QVERIFY (fallback.explanations_.first ().provenance_.detail_.contains ("FN43"));
    rule.conditions_[0].maximum_age_seconds_ = 59;
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);

    rule.conditions_[0].maximum_age_seconds_ = 600;
    sender.grid_ = "FN44";
    sender.provenance_[Field::Grid] = {FactSource::Decode};
    auto const current = RuleSet {{rule}}.evaluate (context);
    QVERIFY (!current.matched_);
    QCOMPARE (current.explanations_.first ().outcome_, Truth::False);
    QCOMPARE (current.explanations_.first ().provenance_.source_, FactSource::Decode);

    rule.conditions_[0].field_ = Field::Bearing;
    rule.conditions_[0].minimum_ = 0.;
    rule.conditions_[0].maximum_ = 0.01;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    sender.grid_ = "FN42";
    QCOMPARE (RuleSet {{rule}}.evaluate (context).explanations_.first ().outcome_, Truth::Unknown);
  }

  Q_SLOT void subdivision_requires_an_unambiguous_unexpired_full_call_mapping ()
  {
    using namespace DecodeRules;
    auto const utc = QDateTime::fromString ("2026-12-09T12:00:00Z", Qt::ISODate);
    QList<SubdivisionMapping> mappings {{"EA8/W1AW", {29, "TF"}, utc.addSecs (60)}};
    QVERIFY ((find_subdivision (mappings, "EA8/W1AW", utc) == SubdivisionKey {29, "TF"}));
    QVERIFY (!find_subdivision (mappings, "W1AW", utc).valid ());
    QVERIFY (!find_subdivision (mappings, "EA8/W1AW", utc.addSecs (60)).valid ());
    mappings << SubdivisionMapping {"EA8/W1AW", {291, "TF"}, utc.addSecs (1)};
    QVERIFY (!find_subdivision (mappings, "EA8/W1AW", utc).valid ());
    QVERIFY ((find_subdivision (mappings, "EA8/W1AW", utc.addSecs (1)) == SubdivisionKey {29, "TF"}));
  }

  Q_SLOT void evidence_collection_is_selective_bounded_and_atomic ()
  {
    using namespace DecodeRules;
    Condition call;
    call.field_ = Field::Callsign;
    call.operator_ = Operator::EqualsAny;
    call.values_ = QStringList {"K1ABC"};
    RuleDefinition rule;
    rule.conditions_ = {call, call};
    auto context = context_for_message ("K1ABC W1AW");
    EvaluationOptions options;
    options.include_diagnostics_ = false;
    options.evidence_rules_.insert (0);
    options.maximum_explanations_ = 3;
    auto result = RuleSet {{rule}}.evaluate (context, options);
    QVERIFY (result.errors_.isEmpty ());
    QCOMPARE (result.matches_.size (), 1);
    QCOMPARE (result.matched_evidence_.size (), 3);
    QVERIFY (result.explanations_.isEmpty ());
    QVERIFY (result.diagnostics_.isEmpty ());
    options.maximum_explanations_ = 2;
    result = RuleSet {{rule}}.evaluate (context, options);
    QVERIFY (!result.errors_.isEmpty ());
    QVERIFY (result.matches_.isEmpty ());
    QVERIFY (result.matched_evidence_.isEmpty ());
    options.maximum_explanations_ = 0;
    rule.conditions_[0].values_ = QStringList {"N0ONE"};
    result = RuleSet {{rule}}.evaluate (context, options);
    QVERIFY (result.errors_.isEmpty ());
    QVERIFY (result.matched_evidence_.isEmpty ());
    options.include_diagnostics_ = true;
    result = RuleSet {{rule}}.evaluate (context, options);
    QVERIFY (!result.errors_.isEmpty ());
    QVERIFY (result.explanations_.isEmpty ());
  }

  Q_SLOT void typed_identity_sets_bind_all_dimensions_to_one_candidate ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("K1ABC VE3XYZ");
    context.calls_[0].dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, "K"};
    context.calls_[0].subdivision_ = {291, "ma"};
    context.calls_[0].cq_zone_ = 5; context.calls_[0].itu_zone_ = 8;
    context.calls_[1].dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, "VE"};
    context.calls_[1].subdivision_ = {1, "ON"};
    context.calls_[1].cq_zone_ = 4; context.calls_[1].itu_zone_ = 4;
    Condition entity; entity.field_ = Field::DXCCIdentity; entity.operator_ = Operator::EqualsAny;
    entity.entities_ = {{EntityKey::Namespace::CTYPrimaryPrefix, "K"}, {EntityKey::Namespace::CTYPrimaryPrefix, "VE"}};
    Condition state; state.field_ = Field::Subdivision; state.operator_ = Operator::EqualsAny;
    state.subdivisions_ = {{291, "MA"}, {291, "CT"}};
    Condition cq; cq.field_ = Field::CQZone; cq.operator_ = Operator::EqualsAny; cq.values_ = QStringList {"4", "5"};
    Condition itu; itu.field_ = Field::ITUZone; itu.operator_ = Operator::EqualsAny; itu.values_ = QStringList {"8", "9"};
    RuleDefinition rule; rule.conditions_ = {entity, state, cq, itu};
    RuleSet set {{rule}};
    QVERIFY2 (set.valid (), qPrintable (set.errors ().join ('\n')));
    auto result = set.evaluate (context);
    QCOMPARE (result.matches_.size (), 1);
    QCOMPARE (result.matches_.first ().candidate_index_, 0);
    context.calls_[0].subdivision_ = {1, "MA"};
    QVERIFY (!set.evaluate (context).matched_);
    context.calls_[0].subdivision_ = {};
    QVERIFY (set.evaluate (context).explanations_.at (1).outcome_ == Truth::Unknown);
    rule.conditions_[0].entities_[0].value_ = QString (257, 'K');
    QVERIFY (!RuleSet {{rule}}.valid ());
    rule.conditions_[0].entities_[0].value_ = "K";
    rule.conditions_[1].subdivisions_[0].code_ = QString (257, 'A');
    QVERIFY (!RuleSet {{rule}}.valid ());
    rule.conditions_[1].subdivisions_[0].code_ = "MA--";
    QVERIFY (!RuleSet {{rule}}.valid ());
    rule.conditions_[1].subdivisions_[0].code_ = "MA";
    rule.conditions_[0].entities_[0].namespace_ = EntityKey::Namespace::WAEPrimaryPrefix;
    QVERIFY (!RuleSet {{rule}}.valid ());
  }

  Q_SLOT void history_scope_resolves_captured_reception_and_utc_boundaries ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.band_ = "6m"; context.mode_ = "MFSK"; context.submode_ = "FT4";
    context.evaluation_utc_ = QDateTime::fromString ("2026-11-06T23:59:59Z", Qt::ISODate);
    HistoryQuery query;
    query.band_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    query.mode_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    query.time_.kind_ = TimeSelector::Kind::TodayUTC;
    HistoryQuery resolved;
    QVERIFY (resolve_history_query (query, context, &resolved));
    QCOMPARE (resolved.band_, QString {"6m"}); QCOMPARE (resolved.mode_, QString {"MFSK"}); QCOMPARE (resolved.submode_, QString {"FT4"});
    QCOMPARE (resolved.since_, QDateTime::fromString ("2026-11-06T00:00:00Z", Qt::ISODate));
    QCOMPARE (resolved.until_, QDateTime::fromString ("2026-11-07T00:00:00Z", Qt::ISODate));
    QVERIFY (validate_history_query (resolved));
    query.band_selector_ = {ScopeSelector::Kind::Specific, "20m", {}};
    query.mode_selector_ = {};
    query.time_ = {};
    QVERIFY (resolve_history_query (query, context, &resolved));
    QCOMPARE (resolved.band_, QString {"20m"}); QVERIFY (resolved.mode_.isEmpty ());
    query.band_ = "6m";
    QVERIFY (!validate_history_query (query));
    query.band_.clear (); query.band_selector_.value_ = "*";
    QVERIFY (!validate_history_query (query));
    query.band_selector_ = {};
    query.mode_ = "*"; QVERIFY (!validate_history_query (query)); query.mode_.clear ();
    query.mode_selector_ = {ScopeSelector::Kind::Specific, "MFSK", "*"};
    QVERIFY (!validate_history_query (query)); query.mode_selector_ = {};
    query.time_.kind_ = TimeSelector::Kind::Interval;
    query.time_.since_ = context.evaluation_utc_;
    query.time_.until_ = query.time_.since_;
    QVERIFY (!validate_history_query (query));
    query.time_.until_ = query.time_.since_.addSecs (1);
    QVERIFY (resolve_history_query (query, context, &resolved));
    QCOMPARE (resolved.until_, context.evaluation_utc_.addSecs (1));
    query.time_.kind_ = TimeSelector::Kind::TodayUTC; query.time_.since_ = {}; query.time_.until_ = {};
    context.evaluation_utc_ = {};
    QVERIFY (!resolve_history_query (query, context, &resolved));
  }

  Q_SLOT void confirmation_policies_keep_unavailable_and_partial_evidence_unknown ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    Condition condition; condition.field_ = Field::History; condition.operator_ = Operator::EqualsAny; condition.values_ = QStringList {"true"};
    condition.history_.criterion_ = HistoryQuery::Criterion::Confirmed;
    condition.history_.confirmation_policy_ = {"lotw-only", {"LoTW"}};
    RuleDefinition rule; rule.conditions_ = {condition};
    auto other = rule; other.id_ = "paper-only"; other.conditions_[0].history_.confirmation_policy_ = {"paper-only", {"Paper"}};
    RuleSet policies {{rule, other}};
    QVERIFY (!policies.evaluate (context).matched_);
    int calls = 0;
    ConfirmationResult evidence; evidence.policy_supported_ = true; evidence.coverage_ = SourceCoverage::Partial;
    evidence.revision_ = 42; evidence.source_id_ = "fixture";
    evidence.evidence_ = {{"LoTW", ConfirmationEvidence::Status::Confirmed, {}, "fixture", 42},
                          {"Paper", ConfirmationEvidence::Status::Uploaded, QDate {2026, 11, 1}, "fixture", 42}};
    context.confirmation_ = [&] (CallCandidate const&, HistoryQuery const&) {++calls; return evidence;};
    context.history_ = [] (CallCandidate const&, HistoryQuery const&) {return HistoryFact {true, true, {}};};
    auto result = policies.evaluate (context);
    QCOMPARE (calls, 2); QCOMPARE (result.matches_.size (), 1);
    QVERIFY (result.explanations_.last ().outcome_ == Truth::Unknown);
    evidence.coverage_ = SourceCoverage::Complete;
    result = policies.evaluate (context);
    QVERIFY (result.explanations_.last ().outcome_ == Truth::False);
    evidence.evidence_[1].status_ = ConfirmationEvidence::Status::Confirmed;
    QCOMPARE (policies.evaluate (context).matches_.size (), 2);
    evidence.policy_supported_ = false;
    QVERIFY (!policies.evaluate (context).matched_);
    rule.conditions_[0].negated_ = true;
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
    evidence.policy_supported_ = true;
    calls = 0;
    RuleSet duplicate {{other, other}};
    QCOMPARE (duplicate.evaluate (context).matches_.size (), 2); QCOMPARE (calls, 1);
    QCOMPARE (evidence.evidence_[1].confirmed_on_, QDate (2026, 11, 1));

    rule.conditions_[0].history_.criterion_ = HistoryQuery::Criterion::WorkedUnconfirmed;
    evidence.evidence_.clear ();
    evidence.coverage_ = SourceCoverage::Partial;
    QCOMPARE (RuleSet {{rule}}.evaluate (context).explanations_.first ().outcome_, Truth::Unknown);
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
    rule.conditions_[0].negated_ = false;
    evidence.coverage_ = SourceCoverage::Complete;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    evidence.evidence_ = {{"LoTW", ConfirmationEvidence::Status::Confirmed, {}, "fixture", 42}};
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
    QVERIFY (!evidence.evidence_[0].confirmed_on_.isValid ());
  }

  Q_SLOT void lotw_listing_and_upload_age_are_independent_of_confirmation ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.evaluation_utc_ = QDateTime {QDate {2026, 11, 6}, QTime {0, 0}, Qt::UTC};
    Condition listed; listed.field_ = Field::LoTWListed; listed.operator_ = Operator::EqualsAny; listed.values_ = QStringList {"true"};
    Condition age; age.field_ = Field::LoTWUploadAge; age.operator_ = Operator::Range; age.has_maximum_ = true; age.maximum_ = 30;
    RuleDefinition rule; rule.conditions_ = {listed, age};
    RuleSet rules {{rule}};
    QVERIFY (rules.valid ()); QVERIFY (!rules.evaluate (context).matched_);
    LotWActivity activity; activity.available_ = true; activity.listed_ = true; activity.last_upload_ = QDate {2026, 10, 7};
    context.lotw_activity_ = [&] (QString const&) {return activity;};
    QVERIFY (rules.evaluate (context).matched_);
    activity.last_upload_ = activity.last_upload_.addDays (-1); QVERIFY (!rules.evaluate (context).matched_);
    activity.last_upload_ = QDate {2026, 11, 7};
    QVERIFY (rules.evaluate (context).explanations_.at (1).outcome_ == Truth::Unknown);
    activity.listed_ = false; rule.conditions_ = {listed}; rule.conditions_[0].negated_ = true;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    activity.available_ = false; QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
  }

  Q_SLOT void recent_grid_predicates_require_opt_in_age_and_direct_precedence ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.observation_id_ = "observation"; context.receiver_id_ = "receiver"; context.session_id_ = "session"; context.receive_period_id_ = "period";
    context.evaluation_utc_ = QDateTime {QDate {2026, 11, 6}, QTime {0, 10}, Qt::UTC};
    context.reception_utc_ = context.evaluation_utc_.addSecs (-10);
    context.observation_utc_ = context.reception_utc_;
    context.has_standard_message_ = context.standard_message_ = true;
    auto& candidate = context.calls_[0]; candidate.recent_grid_ = "FN42AA";
    candidate.recent_grid_provenance_ = {FactSource::RecentDecode, "earlier", context.evaluation_utc_.addSecs (-60), 6};
    Condition recent; recent.field_ = Field::RecentDecodedGrid; recent.operator_ = Operator::GridWithin; recent.values_ = QStringList {"FN42"};
    RuleDefinition rule; rule.conditions_ = {recent};
    QVERIFY (!RuleSet {{rule}}.valid ());
    rule.conditions_[0].maximum_age_seconds_ = 60;
    RuleSet rules {{rule}};
    QVERIFY (rules.evaluate (context).matched_);
    context.evaluation_utc_ = context.evaluation_utc_.addMSecs (1);
    QVERIFY (!rules.evaluate (context).matched_);
    context.evaluation_utc_ = context.evaluation_utc_.addMSecs (-1);
    context.reception_utc_ = context.evaluation_utc_.addSecs (1);
    QVERIFY (!rules.evaluate (context).matched_);
    context.reception_utc_ = context.evaluation_utc_.addSecs (-610);
    context.observation_utc_ = context.evaluation_utc_.addSecs (-601);
    QVERIFY (!rules.evaluate (context).matched_);
    context.reception_utc_ = {};
    QVERIFY (!rules.evaluate (context).matched_);
    context.reception_utc_ = context.evaluation_utc_.addSecs (-10);
    context.observation_utc_ = context.reception_utc_;
    candidate.recent_grid_provenance_.observed_at_ = context.observation_utc_.addSecs (1);
    QVERIFY (!rules.evaluate (context).matched_);
    candidate.recent_grid_provenance_.observed_at_ = context.observation_utc_;
    QVERIFY (rules.evaluate (context).matched_);
    context.reception_utc_ = context.evaluation_utc_.addSecs (-1800);
    candidate.grid_ = "FN42";
    candidate.provenance_[Field::Grid] = {FactSource::Decode, {}};
    QVERIFY (rules.evaluate (context).matched_);
    context.low_confidence_ = true;
    QVERIFY (!rules.evaluate (context).matched_);
    context.low_confidence_ = false;
    context.standard_message_ = false;
    QVERIFY (!rules.evaluate (context).matched_);
    context.standard_message_ = true;
    candidate.grid_ = "DM43"; candidate.provenance_[Field::Grid] = {FactSource::Decode, {}};
    QVERIFY (!rules.evaluate (context).matched_);
    candidate.grid_ = "FN";
    QVERIFY (rules.evaluate (context).explanations_.first ().outcome_ == Truth::Unknown);
    candidate.provenance_[Field::ReportedGrid] = {FactSource::Decode, "reported-observation", context.reception_utc_, 2};
    rule.conditions_[0].field_ = Field::ReportedGrid;
    auto const reported = RuleSet {{rule}}.evaluate (context);
    QCOMPARE (reported.explanations_.first ().provenance_.source_id_, QString {"reported-observation"});
    QCOMPARE (reported.explanations_.first ().provenance_.observed_at_, context.reception_utc_);
    candidate.grid_.clear ();
    rule.conditions_[0].field_ = Field::ReportedGrid;
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
    context.playback_ = true; QVERIFY (!rules.evaluate (context).matched_);
    context.playback_ = false; context.observation_id_ = "   "; QVERIFY (!rules.evaluate (context).matched_);
  }

  Q_SLOT void nested_expressions_preserve_candidate_binding_and_unknown ()
  {
    using namespace DecodeRules;
    Condition call; call.field_ = Field::Callsign; call.operator_ = Operator::EqualsAny; call.values_ << "K1ABC";
    Condition grid; grid.field_ = Field::Grid; grid.operator_ = Operator::GridWithin; grid.values_ << "FN";
    Expression a; a.kind_ = Expression::Kind::Predicate; a.condition_ = call;
    Expression b; b.kind_ = Expression::Kind::Predicate; b.condition_ = grid;
    RuleDefinition rule; rule.expression_.kind_ = Expression::Kind::All; rule.expression_.children_ << a << b;
    auto context = context_for_message ("K1ABC W2XYZ");
    context.calls_[1].grid_ = "FN42";
    RuleSet rules {{rule}};
    QVERIFY (rules.valid ());
    QVERIFY (!rules.evaluate (context).matched_);
    context.calls_[0].grid_ = "FN31";
    QVERIFY (rules.evaluate (context).matched_);
    rule.expression_.kind_ = Expression::Kind::Not; rule.expression_.children_ = {b};
    context.calls_[0].grid_.clear (); context.calls_[1].grid_.clear ();
    auto result = RuleSet {{rule}}.evaluate (context);
    QVERIFY (!result.matched_);
    QVERIFY (!result.explanations_.isEmpty ());
    QVERIFY (result.explanations_.last ().outcome_ == Truth::Unknown);
  }

  Q_SLOT void nested_boolean_groups_use_three_valued_logic ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC"); context.mode_ = "FT8";
    Expression mode; mode.kind_ = Expression::Kind::Predicate; mode.condition_.field_ = Field::Mode;
    mode.condition_.operator_ = Operator::EqualsAny; mode.condition_.values_ << "FT8";
    Expression grid; grid.kind_ = Expression::Kind::Predicate; grid.condition_.field_ = Field::Grid;
    grid.condition_.operator_ = Operator::GridWithin; grid.condition_.values_ << "FN";
    Expression either; either.kind_ = Expression::Kind::Any; either.children_ << grid << mode;
    RuleDefinition rule; rule.expression_.kind_ = Expression::Kind::All; rule.expression_.children_ << either << mode;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    context.mode_ = "FT4";
    auto result = RuleSet {{rule}}.evaluate (context);
    QVERIFY (!result.matched_);
    QVERIFY (result.explanations_.last ().outcome_ == Truth::False);
    rule.expression_ = either;
    result = RuleSet {{rule}}.evaluate (context);
    QVERIFY (result.explanations_.last ().outcome_ == Truth::Unknown);
  }

  Q_SLOT void grid_predicates_respect_precision_and_date_line ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    context.calls_[0].grid_ = "FN";
    Condition condition; condition.field_ = Field::Grid; condition.operator_ = Operator::GridWithin; condition.values_ << "FN42";
    RuleDefinition rule; rule.conditions_ << condition;
    auto result = RuleSet {{rule}}.evaluate (context);
    QVERIFY (!result.matched_);
    QVERIFY (result.explanations_.first ().outcome_ == Truth::Unknown);
    rule.conditions_[0].operator_ = Operator::GridIntersects;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    context.calls_[0].grid_ = "AJ00";
    rule.conditions_[0].has_rectangle_ = true;
    rule.conditions_[0].rectangle_ = {170., 0., -170., 10.};
    rule.conditions_[0].operator_ = Operator::GridWithin;
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    context.calls_[0].grid_ = "AC09XX99";
    rule.conditions_[0].has_rectangle_ = false;
    rule.conditions_[0].values_ = QStringList {"AC09"};
    QVERIFY (RuleSet {{rule}}.evaluate (context).matched_);
    context.calls_[0].grid_ = "ZZ99";
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
  }

  Q_SLOT void scoped_history_is_memoized_and_preserves_known_false ()
  {
    using namespace DecodeRules;
    auto context = context_for_message ("CQ K1ABC");
    int queries = 0;
    context.history_ = [&] (CallCandidate const&, HistoryQuery const& query) {
      ++queries;
      return HistoryFact {true, query.band_ == "6m", {FactSource::Logbook, "local-adif"}};
    };
    RuleDefinition rule;
    Condition condition; condition.field_ = Field::History; condition.operator_ = Operator::EqualsAny; condition.values_ << "false";
    condition.history_.band_ = "20m"; condition.history_.mode_ = "FT8";
    rule.conditions_ << condition;
    auto second = rule; second.id_ = "second";
    auto result = RuleSet {{rule, second}}.evaluate (context);
    QCOMPARE (queries, 1);
    QCOMPARE (result.matches_.size (), 2);
    QVERIFY (result.explanations_.first ().provenance_.source_ == FactSource::Logbook);
    second.conditions_[0].history_.band_ = "6m";
    queries = 0;
    result = RuleSet {{rule, second}}.evaluate (context);
    QCOMPARE (queries, 2);
    QCOMPARE (result.matches_.size (), 1);
    context.history_ = {};
    QVERIFY (!RuleSet {{rule}}.evaluate (context).matched_);
  }

  Q_SLOT void expression_validation_bounds_depth_and_rejects_ambiguous_inputs ()
  {
    using namespace DecodeRules;
    Expression leaf; leaf.kind_ = Expression::Kind::Predicate;
    leaf.condition_.field_ = Field::Mode; leaf.condition_.operator_ = Operator::EqualsAny; leaf.condition_.values_ << "FT8";
    RuleDefinition rule; rule.expression_ = leaf;
    for (int i = 0; i < 33; ++i) {Expression parent; parent.kind_ = Expression::Kind::Not; parent.children_ << rule.expression_; rule.expression_ = parent;}
    QVERIFY (!RuleSet {{rule}}.valid ());
    rule.expression_ = leaf; rule.conditions_ << leaf.condition_;
    QVERIFY (!RuleSet {{rule}}.valid ());
    RuleDefinition bad_pattern; bad_pattern.pattern_ = "CQ";
    bad_pattern.mode_ = static_cast<PatternMode> (255);
    QVERIFY (!RuleSet {{bad_pattern}}.valid ());
    bad_pattern.mode_ = PatternMode::Simple; bad_pattern.simple_match_ = static_cast<SimpleMatch> (255);
    QVERIFY (!RuleSet {{bad_pattern}}.valid ());
    bad_pattern.simple_match_ = SimpleMatch::Token; bad_pattern.mode_ = PatternMode::Structured;
    QVERIFY (!RuleSet {{bad_pattern}}.valid ());
    Condition numeric; numeric.field_ = Field::SNR; numeric.operator_ = Operator::Contains; numeric.values_ << "1";
    RuleDefinition invalid; invalid.conditions_ << numeric;
    QVERIFY (!RuleSet {{invalid}}.valid ());
    rule.conditions_.clear (); rule.expression_.kind_ = Expression::Kind::All; rule.expression_.children_.clear ();
    QVERIFY (!RuleSet {{rule}}.valid ());
  }

  Q_SLOT void directional_call_matching_data ()
  {
    QTest::addColumn<QString> ("configured_entries");
    QTest::addColumn<QString> ("directional_call");
    QTest::addColumn<bool> ("matches");

    QTest::newRow ("first entry") << "DX,POTA,SOTA," << "DX" << true;
    QTest::newRow ("middle entry") << "DX,POTA,SOTA," << "POTA" << true;
    QTest::newRow ("last entry") << "DX,POTA,SOTA," << "SOTA" << true;
    QTest::newRow ("last without trailing comma") << "DX,POTA,SOTA" << "SOTA" << true;
    QTest::newRow ("documented spaces") << "DX, POTA, SOTA," << "POTA" << true;
    QTest::newRow ("single entry") << "POTA" << "POTA" << true;
    QTest::newRow ("single trailing comma") << "POTA," << "POTA" << true;
    QTest::newRow ("legacy leading comma") << ",POTA," << "POTA" << true;
    QTest::newRow ("empty fields") << ",, POTA ,," << "POTA" << true;
    QTest::newRow ("lowercase entry") << "dx,pota," << "POTA" << true;
    QTest::newRow ("callsign suffix") << "K1DX," << "DX" << false;
    QTest::newRow ("longer token") << "NOTPOTA," << "POTA" << false;
    QTest::newRow ("prefix syntax") << "VK;ZL;T88;" << "VK" << false;
    QTest::newRow ("missing entry") << "DX,POTA," << "SOTA" << false;
    QTest::newRow ("empty configuration") << "" << "DX" << false;
    QTest::newRow ("empty directional call") << "DX," << "" << false;
  }

  Q_SLOT void directional_call_matching ()
  {
    QFETCH (QString, configured_entries);
    QFETCH (QString, directional_call);
    QFETCH (bool, matches);

    QCOMPARE (HighlightingRules::matchesDirectionalCall (configured_entries, directional_call), matches);
  }

  Q_SLOT void callsign_prefix_matching_data ()
  {
    QTest::addColumn<QString> ("configured_entries");
    QTest::addColumn<QString> ("call");
    QTest::addColumn<bool> ("matches");

    QTest::newRow ("exact callsign") << "W1AW," << "W1AW" << true;
    QTest::newRow ("exact callsign, no match") << "W1AW," << "K1ABC" << false;
    QTest::newRow ("3-char prefix") << ";OK9;" << "OK9ABC" << true;
    QTest::newRow ("3-char prefix, unanchored substring is not a match") << ";HOK9;" << "OK9ABC" << false;
    QTest::newRow ("2-char prefix") << ";VK;" << "VK2ABC" << true;
    QTest::newRow ("bare 1-char prefix matches digit-second call") << ";K;" << "K1ABC" << true;
    QTest::newRow ("bare 1-char prefix does not match compound entity") << ";K;" << "KH6ABC" << false;
    QTest::newRow ("wildcard 1-char prefix matches digit-second call") << ";K*;" << "K1ABC" << true;
    QTest::newRow ("wildcard 1-char prefix matches compound entity") << ";K*;" << "KH6ABC" << true;
    QTest::newRow ("exclusion overrides wildcard for 3-char prefix") << ";K*;!KH6!" << "KH6ABC" << false;
    QTest::newRow ("exclusion overrides wildcard for 2-char prefix") << ";K*;!KL!" << "KL7ABC" << false;
    QTest::newRow ("all three named exclusions apply") << ";K*;!KH6!KL!KP!" << "KP4ABC" << false;
    QTest::newRow ("exclusion does not affect plain matches") << ";K*;!KH6!" << "K1ABC" << true;
    QTest::newRow ("exclusion does not affect an unrelated 2-char prefix") << ";K*;VK;!KH6!" << "VK2ABC" << true;
    QTest::newRow ("no configured entries") << "" << "K1ABC" << false;
    QTest::newRow ("call too short") << ";K*;" << "K1" << false;
    QTest::newRow ("documented format's first prefix has no leading semicolon")
        << "VK;ZL;T88;" << "VK2ABC" << true;
    QTest::newRow ("exact callsign does not match as a substring tail of a longer entry")
        << "AK1ABC," << "K1ABC" << false;
    QTest::newRow ("exact callsign still matches when properly delimited alongside a longer entry")
        << "AK1ABC,K1ABC," << "K1ABC" << true;
  }

  Q_SLOT void callsign_prefix_matching ()
  {
    QFETCH (QString, configured_entries);
    QFETCH (QString, call);
    QFETCH (bool, matches);

    QCOMPARE (HighlightingRules::matchesCallsignPrefix (configured_entries, call), matches);
  }

  Q_SLOT void rule_set_matches_advanced_patterns ()
  {
    HighlightingRules::Rule rule;
    rule.name_ = "Activations";
    rule.pattern_ = R"(\b(?:POTA|SOTA)\b)";
    rule.mode_ = HighlightingRules::PatternMode::Advanced;
    rule.color_ = HighlightingRules::Color::Orange;
    rule.wanted_ = false;

    auto const evaluation = HighlightingRules::RuleSet {{rule}}.evaluate ("CQ POTA and SOTA");
    auto const highlighting = HighlightingRules::apply_highlighting ({rule}, evaluation);

    QVERIFY (evaluation.matched_);
    QVERIFY (evaluation.matches_.size () == 1);
    QVERIFY (!highlighting.wanted_);
    QCOMPARE (highlighting.matches_.size (), 2);
    QCOMPARE (highlighting.matches_.at (0).start_, 3);
    QCOMPARE (highlighting.matches_.at (0).length_, 4);
    QCOMPARE (highlighting.matches_.at (1).start_, 12);
    QCOMPARE (highlighting.matches_.at (1).length_, 4);
    QCOMPARE (static_cast<int> (highlighting.matches_.at (0).color_), static_cast<int> (HighlightingRules::Color::Orange));
  }

  Q_SLOT void rule_set_simple_prefix_matches_a_call_not_a_bare_token ()
  {
    HighlightingRules::Rule rule;
    rule.pattern_ = ";VK;";
    rule.color_ = HighlightingRules::Color::Orange;

    QVERIFY (!HighlightingRules::RuleSet {{rule}}.evaluate ("CQ VK").matched_);
    QVERIFY (HighlightingRules::RuleSet {{rule}}.evaluate ("CQ VK2ABC").matched_);
  }

  Q_SLOT void rule_set_preserves_disjoint_colors_and_priority ()
  {
    HighlightingRules::Rule orange;
    orange.pattern_ = R"(\bPOTA\b)";
    orange.mode_ = HighlightingRules::PatternMode::Advanced;
    orange.color_ = HighlightingRules::Color::Orange;

    HighlightingRules::Rule blue;
    blue.pattern_ = R"(\b(?:POTA|SOTA)\b)";
    blue.mode_ = HighlightingRules::PatternMode::Advanced;
    blue.color_ = HighlightingRules::Color::Blue;

    auto const evaluation = HighlightingRules::RuleSet {{orange, blue}}.evaluate ("POTA SOTA");
    auto const highlighting = HighlightingRules::apply_highlighting ({orange, blue}, evaluation);

    QCOMPARE (highlighting.matches_.size (), 2);
    QCOMPARE (static_cast<int> (highlighting.matches_.at (0).color_), static_cast<int> (HighlightingRules::Color::Orange));
    QCOMPARE (static_cast<int> (highlighting.matches_.at (1).color_), static_cast<int> (HighlightingRules::Color::Blue));
    QCOMPARE (highlighting.matches_.at (1).start_, 5);
  }

  Q_SLOT void highlighting_rejects_overlapping_spans_in_priority_order ()
  {
    HighlightingRules::Rule first;
    first.pattern_ = "POTA";
    first.mode_ = HighlightingRules::PatternMode::Advanced;
    first.color_ = HighlightingRules::Color::Orange;

    HighlightingRules::Rule second;
    second.pattern_ = "OTA";
    second.mode_ = HighlightingRules::PatternMode::Advanced;
    second.color_ = HighlightingRules::Color::Blue;

    auto const evaluation = HighlightingRules::RuleSet {{first, second}}.evaluate ("POTA");
    auto const highlighting = HighlightingRules::apply_highlighting ({first, second}, evaluation);

    QCOMPARE (highlighting.matches_.size (), 1);
    QCOMPARE (highlighting.matches_.first ().start_, 0);
    QCOMPARE (highlighting.matches_.first ().length_, 4);
    QCOMPARE (static_cast<int> (highlighting.matches_.first ().color_), static_cast<int> (HighlightingRules::Color::Orange));
  }

  Q_SLOT void highlighting_accepts_adjacent_spans_across_word_boundaries ()
  {
    QString message (63, QChar {'x'});
    message += "ABCD";

    HighlightingRules::Rule first;
    first.pattern_ = "AB";
    first.mode_ = HighlightingRules::PatternMode::Advanced;
    first.color_ = HighlightingRules::Color::Orange;

    HighlightingRules::Rule second;
    second.pattern_ = "CD";
    second.mode_ = HighlightingRules::PatternMode::Advanced;
    second.color_ = HighlightingRules::Color::Blue;

    auto const evaluation = HighlightingRules::RuleSet {{first, second}}.evaluate (message);
    auto const highlighting = HighlightingRules::apply_highlighting ({first, second}, evaluation);

    QCOMPARE (highlighting.matches_.size (), 2);
    QCOMPARE (highlighting.matches_.at (0).start_, 63);
    QCOMPARE (highlighting.matches_.at (0).length_, 2);
    QCOMPARE (highlighting.matches_.at (1).start_, 65);
    QCOMPARE (highlighting.matches_.at (1).length_, 2);
  }

  Q_SLOT void structured_conditions_deduplicate_overlapping_spans ()
  {
    HighlightingRules::Rule rule;
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition token;
    token.field_ = HighlightingRules::Field::Message;
    token.operator_ = HighlightingRules::Operator::ContainsToken;
    token.values_ << "POTA";
    HighlightingRules::Condition regex;
    regex.field_ = HighlightingRules::Field::Message;
    regex.operator_ = HighlightingRules::Operator::Regex;
    regex.values_ << "POTA";
    rule.conditions_ << token << regex;

    auto const evaluation = HighlightingRules::RuleSet {{rule}}.evaluate ("POTA");

    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().spans_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().spans_.first ().start_, 0);
    QCOMPARE (evaluation.matches_.first ().spans_.first ().length_, 4);
  }

  Q_SLOT void rule_set_accumulates_wanted_matches ()
  {
    HighlightingRules::Rule alert;
    alert.pattern_ = R"(\bPOTA\b)";
    alert.mode_ = HighlightingRules::PatternMode::Advanced;
    alert.color_ = HighlightingRules::Color::None;
    alert.wanted_ = true;

    HighlightingRules::Rule blue;
    blue.pattern_ = R"(\bSOTA\b)";
    blue.mode_ = HighlightingRules::PatternMode::Advanced;
    blue.color_ = HighlightingRules::Color::Blue;
    blue.wanted_ = false;

    auto const evaluation = HighlightingRules::RuleSet {{alert, blue}}.evaluate ("POTA SOTA");
    auto const highlighting = HighlightingRules::apply_highlighting ({alert, blue}, evaluation);

    QVERIFY (evaluation.matched_);
    QVERIFY (highlighting.wanted_);
    QCOMPARE (highlighting.matches_.size (), 1);
    QCOMPARE (static_cast<int> (highlighting.matches_.first ().color_), static_cast<int> (HighlightingRules::Color::Blue));
  }

  Q_SLOT void rule_set_honors_color_enablement ()
  {
    HighlightingRules::Rule orange;
    orange.pattern_ = "POTA";
    orange.mode_ = HighlightingRules::PatternMode::Advanced;
    orange.color_ = HighlightingRules::Color::Orange;
    orange.wanted_ = true;

    auto const disabled = HighlightingRules::RuleSet {{orange}}.evaluate ("POTA");
    auto const disabled_highlighting = HighlightingRules::apply_highlighting ({orange}, disabled, false, true);
    QVERIFY (disabled.matched_);
    QVERIFY (!disabled_highlighting.wanted_);
    QVERIFY (disabled_highlighting.matches_.isEmpty ());

    auto const enabled = HighlightingRules::RuleSet {{orange}}.evaluate ("POTA");
    auto const enabled_highlighting = HighlightingRules::apply_highlighting ({orange}, enabled, true, true);
    QVERIFY (enabled.matched_);
    QVERIFY (enabled_highlighting.wanted_);
    QCOMPARE (enabled_highlighting.matches_.size (), 1);
  }

  Q_SLOT void rule_set_validates_advanced_patterns ()
  {
    HighlightingRules::Rule invalid;
    invalid.mode_ = HighlightingRules::PatternMode::Advanced;
    invalid.pattern_ = "(";
    QVERIFY (!HighlightingRules::RuleSet {{invalid}}.valid ());

    HighlightingRules::Rule empty_match;
    empty_match.mode_ = HighlightingRules::PatternMode::Advanced;
    empty_match.pattern_ = "a*";
    QVERIFY (!HighlightingRules::RuleSet {{empty_match}}.valid ());

    HighlightingRules::Rule case_sensitive;
    case_sensitive.mode_ = HighlightingRules::PatternMode::Advanced;
    case_sensitive.pattern_ = "pota";
    case_sensitive.case_sensitive_ = true;
    QVERIFY (!HighlightingRules::RuleSet {{case_sensitive}}.evaluate ("POTA").matched_);
    case_sensitive.case_sensitive_ = false;
    QVERIFY (HighlightingRules::RuleSet {{case_sensitive}}.evaluate ("POTA").matched_);
  }

  Q_SLOT void legacy_entries_migrate_and_serialize ()
  {
    auto const migrated = HighlightingRules::parseLegacyEntries ("VK;ZL;T88;", HighlightingRules::Color::Orange);
    QCOMPARE (migrated.size (), 1);
    QCOMPARE (migrated.first ().pattern_, QString {"VK;ZL;T88;"});
    QCOMPARE (migrated.first ().simple_match_, HighlightingRules::SimpleMatch::LegacyList);
    QVERIFY (HighlightingRules::matchesCallsignPrefix ("VK;ZL;T88;", "VK2ABC"));

    auto const directional = HighlightingRules::parseLegacyEntries ("DX,POTA,SOTA,", HighlightingRules::Color::Orange);
    QCOMPARE (directional.size (), 1);
    QCOMPARE (directional.first ().pattern_, QString {"DX,POTA,SOTA,"});

    auto const wildcard = HighlightingRules::parseLegacyEntries (";K*;!KH6!KL!KP!", HighlightingRules::Color::Blue);
    QCOMPARE (wildcard.size (), 1);
    QCOMPARE (wildcard.first ().pattern_, QString {";K*;!KH6!KL!KP!"});
    QVERIFY (HighlightingRules::matchesCallsignPrefix (wildcard.first ().pattern_, "K1ABC"));
    QVERIFY (!HighlightingRules::matchesCallsignPrefix (wildcard.first ().pattern_, "KH6ABC"));

    HighlightingRules::RuleItems rules = migrated;
    rules.append (wildcard);
    auto const serialized_orange = HighlightingRules::serializeLegacyEntries (rules, HighlightingRules::Color::Orange);
    QVERIFY (serialized_orange.contains ("VK;"));
    QVERIFY (serialized_orange.contains ("ZL;"));
    QVERIFY (serialized_orange.contains ("T88;"));
    QVERIFY (HighlightingRules::matchesCallsignPrefix (serialized_orange, "VK2ABC"));
    QVERIFY (HighlightingRules::matchesCallsignPrefix (serialized_orange, "ZL2ABC"));

    HighlightingRules::Rule exact;
    exact.pattern_ = "K1JT";
    exact.color_ = HighlightingRules::Color::Orange;
    HighlightingRules::RuleItems mixed {migrated.first (), exact};
    auto const serialized_mixed = HighlightingRules::serializeLegacyEntries (mixed, HighlightingRules::Color::Orange);
    QCOMPARE (serialized_mixed, QString {"VK;ZL;T88;,K1JT,"});
    QVERIFY (HighlightingRules::matchesCallsignPrefix (serialized_mixed, "VK2ABC"));
    QVERIFY (HighlightingRules::matchesCallsignPrefix (serialized_mixed, "K1JT"));
  }

  Q_SLOT void legacy_lists_match_only_the_original_inputs_data ()
  {
    QTest::addColumn<QString> ("entries");
    QTest::addColumn<QString> ("message");
    QTest::addColumn<QString> ("highlighted");
    QTest::newRow ("sender") << "K1ABC," << "W9XYZ K1ABC -10" << "K1ABC";
    QTest::newRow ("destination") << "K1ABC," << "K1ABC W9XYZ -10" << "";
    QTest::newRow ("sender-is-destination-suffix") << "W9XYZ," << "EW9XYZ W9XYZ -10" << "W9XYZ";
    QTest::newRow ("prefix-sender") << ";K*;!KH6!KL!KP!" << "CQ K1ABC FN42" << "K1ABC";
    QTest::newRow ("prefix-grid") << ";K*;!KH6!KL!KP!" << "CQ OH1ABC KN20" << "";
    QTest::newRow ("excluded-grid") << ";K*;!KH6!KL!KP!" << "CQ OH1ABC KP20" << "";
    QTest::newRow ("cq-token") << ";C*;" << "CQ W9XYZ EN50" << "";
    QTest::newRow ("tu-token") << ";T*;" << "K1ABC W9XYZ TU" << "";
    QTest::newRow ("rr73-token") << ";R*;" << "K1ABC W9XYZ RR73" << "";
    QTest::newRow ("rrr-token") << ";R*;" << "K1ABC W9XYZ RRR" << "";
    QTest::newRow ("directional") << "DX," << "CQ DX W9XYZ EN50" << "DX";
    QTest::newRow ("directional-not-cq") << "DX," << "W9XYZ K1ABC DX" << "";
    QTest::newRow ("bare-cq-sender") << "K1ABC" << "CQ K1ABC FN42" << "K1ABC";
    QTest::newRow ("bare-call-no-comma") << "K1ABC" << "W9XYZ K1ABC -10" << "";
    QTest::newRow ("literal-grid") << "FN42," << "CQ K1ABC FN42" << "FN42";
    QTest::newRow ("literal-grid-substring") << "FN42AB," << "CQ K1ABC FN42" << "FN42";
    QTest::newRow ("global-exclusion") << "KH6ABC,;K*;!KH6!KL!KP!" << "W9XYZ KH6ABC -10" << "";
    QTest::newRow ("directional-independent-of-exclusion") << "KH6ABC,;K*;!KH6!KL!KP!" << "CQ KH6ABC BL11" << "KH6ABC";
    QTest::newRow ("case-sensitive-call") << "k1abc," << "W9XYZ K1ABC -10" << "";
    QTest::newRow ("case-insensitive-directional") << "dx," << "CQ DX K1ABC FN42" << "DX";
    QTest::newRow ("literal-whitespace") << " K1ABC," << "W9XYZ K1ABC -10" << "";
  }

  Q_SLOT void legacy_lists_match_only_the_original_inputs ()
  {
    using namespace DecodeRules;
    QFETCH (QString, entries);
    QFETCH (QString, message);
    QFETCH (QString, highlighted);
    auto const rules = parseLegacyEntries (entries, Color::Orange);
    RuleSet set {definitions_for (rules)};
    QVERIFY (set.valid ());
    auto const evaluation = set.evaluate (message);
    auto const result = apply_highlighting (rules, evaluation);
    QCOMPARE (evaluation.matched_, !highlighted.isEmpty ());
    QCOMPARE (result.wanted_, !highlighted.isEmpty ());
    QCOMPARE (result.matches_.size (), highlighted.isEmpty () ? 0 : 1);
    if (!highlighted.isEmpty ())
      {
        QCOMPARE (message.mid (result.matches_.first ().start_, result.matches_.first ().length_), highlighted);
        QCOMPARE (result.matches_.first ().start_, message.lastIndexOf (highlighted));
      }
    QVERIFY (!apply_highlighting (rules, evaluation, false, false).wanted_);
  }

  Q_SLOT void legacy_lists_are_compact_and_isolate_unsupported_prefixes ()
  {
    using namespace DecodeRules;
    QString entries {";VK9X;,"};
    for (int i = 0; i < 1200; ++i) entries += QString {"K1A%1,"}.arg (i);
    auto rules = parseLegacyEntries (entries, Color::Blue);
    rules.append (parseLegacyEntries ("K1A1199,", Color::Orange));
    QCOMPARE (rules.size (), 2);
    RuleSet set {definitions_for (rules)};
    QVERIFY2 (set.valid (), qPrintable (set.errors ().join ('\n')));
    auto const result = set.evaluate ("CQ K1A1199 FN42");
    QCOMPARE (result.matches_.size (), 2);
    auto const highlighted = apply_highlighting (rules, result);
    QCOMPARE (highlighted.matches_.size (), 1);
    QCOMPARE (highlighted.matches_.first ().color_, Color::Blue);
    QVERIFY (highlighted.wanted_);
    QVERIFY (set.evaluate ("CQ K1A0 FN42").matched_);
    QVERIFY (!set.evaluate ("CQ VK9XX OH11").matched_);
    RuleDefinition oversized;
    oversized.pattern_ = QString (4097, 'A');
    QVERIFY (!RuleSet {{oversized}}.valid ());
    RuleDefinitions too_many;
    oversized.pattern_ = "K1ABC";
    for (int i = 0; i < 1025; ++i) too_many << oversized;
    QVERIFY (!RuleSet {too_many}.valid ());
  }



  Q_SLOT void structured_conditions_match_same_call_candidate ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC FN20";
    HighlightingRules::CallCandidate call;
    call.callsign_ = "K1ABC";
    call.full_callsign_ = "K1ABC";
    call.prefix_ = "K1";
    call.grid_ = "FN20";
    call.call_start_ = 3;
    call.call_length_ = 5;
    call.grid_start_ = 9;
    call.grid_length_ = 4;
    call.is_cq_ = true;
    call.is_target_ = true;
    context.calls_ << call;

    HighlightingRules::Rule rule;
    rule.name_ = "CQ activation";
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    rule.color_ = HighlightingRules::Color::Orange;
    HighlightingRules::Condition callsign;
    callsign.field_ = HighlightingRules::Field::Callsign;
    callsign.operator_ = HighlightingRules::Operator::EqualsAny;
    callsign.values_ << "K1ABC";
    callsign.role_ = HighlightingRules::CallRole::CQ;
    HighlightingRules::Condition grid;
    grid.field_ = HighlightingRules::Field::Grid;
    grid.operator_ = HighlightingRules::Operator::EqualsAny;
    grid.values_ << "FN20";
    grid.role_ = HighlightingRules::CallRole::CQ;
    rule.conditions_ << callsign << grid;

    auto const evaluation = HighlightingRules::RuleSet {{rule}}.evaluate (context);
    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().spans_.size (), 2);
    QCOMPARE (evaluation.matches_.first ().spans_.first ().start_, 3);
    QCOMPARE (evaluation.matches_.first ().spans_.first ().length_, 5);
  }

  Q_SLOT void structured_conditions_do_not_mix_callsigns ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "K1ABC FN20 VK2XYZ QF56";
    HighlightingRules::CallCandidate first;
    first.callsign_ = first.full_callsign_ = "K1ABC";
    first.grid_ = "FN20";
    first.call_start_ = 0;
    first.call_length_ = 5;
    first.grid_start_ = 6;
    first.grid_length_ = 4;
    HighlightingRules::CallCandidate second;
    second.callsign_ = second.full_callsign_ = "VK2XYZ";
    second.grid_ = "QF56";
    second.call_start_ = 11;
    second.call_length_ = 6;
    second.grid_start_ = 18;
    second.grid_length_ = 4;
    context.calls_ << first << second;

    HighlightingRules::Rule rule;
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition callsign;
    callsign.field_ = HighlightingRules::Field::Callsign;
    callsign.operator_ = HighlightingRules::Operator::StartsWith;
    callsign.values_ << "K";
    HighlightingRules::Condition grid;
    grid.field_ = HighlightingRules::Field::Grid;
    grid.operator_ = HighlightingRules::Operator::EqualsAny;
    grid.values_ << "QF56";
    rule.conditions_ << callsign << grid;

    QVERIFY (!HighlightingRules::RuleSet {{rule}}.evaluate (context).matched_);
  }

  Q_SLOT void structured_conditions_support_not_and_missing_fields ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC";
    HighlightingRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;

    HighlightingRules::Rule excluded;
    excluded.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition positive;
    positive.field_ = HighlightingRules::Field::CallsignPrefix;
    positive.operator_ = HighlightingRules::Operator::StartsWith;
    positive.values_ << "K";
    HighlightingRules::Condition negative;
    negative.field_ = HighlightingRules::Field::CallsignPrefix;
    negative.operator_ = HighlightingRules::Operator::StartsWith;
    negative.values_ << "K1";
    negative.negated_ = true;
    excluded.conditions_ << positive << negative;
    QVERIFY (!HighlightingRules::RuleSet {{excluded}}.evaluate (context).matched_);

    HighlightingRules::Rule unknown;
    unknown.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition missing;
    missing.field_ = HighlightingRules::Field::DXCCEntity;
    missing.operator_ = HighlightingRules::Operator::EqualsAny;
    missing.values_ << "United States";
    missing.negated_ = true;
    unknown.conditions_ << missing;
    QVERIFY (!HighlightingRules::RuleSet {{unknown}}.evaluate (context).matched_);

    HighlightingRules::Condition present;
    present.field_ = HighlightingRules::Field::Callsign;
    present.operator_ = HighlightingRules::Operator::IsPresent;
    HighlightingRules::Condition missing_grid;
    missing_grid.field_ = HighlightingRules::Field::Grid;
    missing_grid.operator_ = HighlightingRules::Operator::IsMissing;
    HighlightingRules::Rule presence;
    presence.mode_ = HighlightingRules::PatternMode::Structured;
    presence.conditions_ << present << missing_grid;
    QVERIFY (HighlightingRules::RuleSet {{presence}}.evaluate (context).matched_);
  }

  Q_SLOT void structured_conditions_invert_presence_predicates ()
  {
    DecodeRules::DecodeContext context;
    context.band_ = "20m";

    HighlightingRules::Rule present;
    present.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition band_present;
    band_present.field_ = HighlightingRules::Field::Band;
    band_present.operator_ = HighlightingRules::Operator::IsPresent;
    band_present.negated_ = true;
    present.conditions_ << band_present;
    QVERIFY (!HighlightingRules::RuleSet {{present}}.evaluate (context).matched_);

    context.band_.clear ();
    QVERIFY (HighlightingRules::RuleSet {{present}}.evaluate (context).matched_);

    HighlightingRules::Condition band_missing;
    band_missing.field_ = HighlightingRules::Field::Band;
    band_missing.operator_ = HighlightingRules::Operator::IsMissing;
    band_missing.negated_ = true;
    HighlightingRules::Rule not_missing;
    not_missing.mode_ = HighlightingRules::PatternMode::Structured;
    not_missing.conditions_ << band_missing;
    QVERIFY (!HighlightingRules::RuleSet {{not_missing}}.evaluate (context).matched_);

    context.band_ = "20m";
    QVERIFY (HighlightingRules::RuleSet {{not_missing}}.evaluate (context).matched_);
  }

  Q_SLOT void structured_all_rules_emit_one_match_for_mixed_conditions ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC";
    DecodeRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;

    DecodeRules::RuleDefinition rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition message;
    message.field_ = DecodeRules::Field::Message;
    message.operator_ = DecodeRules::Operator::ContainsToken;
    message.values_ << "CQ";
    DecodeRules::Condition callsign;
    callsign.field_ = DecodeRules::Field::Callsign;
    callsign.operator_ = DecodeRules::Operator::EqualsAny;
    callsign.values_ << "K1ABC";
    rule.conditions_ << message << callsign;

    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate (context);
    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().candidate_index_, 0);
  }

  Q_SLOT void structured_missing_call_fields_match_without_candidates ()
  {
    DecodeRules::RuleDefinition rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition missing;
    missing.field_ = DecodeRules::Field::Callsign;
    missing.operator_ = DecodeRules::Operator::IsMissing;
    rule.conditions_ << missing;

    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate (DecodeRules::DecodeContext {});
    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().candidate_index_, -1);
  }

  Q_SLOT void message_context_assigns_target_calls_and_skips_grids ()
  {
    HighlightingRules::Rule target;
    target.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition target_call;
    target_call.field_ = HighlightingRules::Field::Callsign;
    target_call.operator_ = HighlightingRules::Operator::EqualsAny;
    target_call.role_ = HighlightingRules::CallRole::Target;
    target_call.values_ << "W1AW";
    target.conditions_ << target_call;

    QVERIFY (HighlightingRules::RuleSet {{target}}.evaluate ("K1ABC W1AW").matched_);
    QVERIFY (!HighlightingRules::RuleSet {{target}}.evaluate ("W1AW K1ABC").matched_);

    HighlightingRules::Rule grid_as_call;
    grid_as_call.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition call;
    call.field_ = HighlightingRules::Field::Callsign;
    call.operator_ = HighlightingRules::Operator::EqualsAny;
    call.values_ << "FN20";
    grid_as_call.conditions_ << call;
    QVERIFY (!HighlightingRules::RuleSet {{grid_as_call}}.evaluate ("CQ K1ABC FN20").matched_);
  }

  Q_SLOT void generic_matches_identify_rules_and_candidates ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC FN20";
    DecodeRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;

    DecodeRules::RuleDefinition rule;
    rule.id_ = "needed-grid";
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition condition;
    condition.field_ = DecodeRules::Field::Callsign;
    condition.operator_ = DecodeRules::Operator::EqualsAny;
    condition.values_ << "K1ABC";
    rule.conditions_ << condition;

    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate (context);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().rule_id_, QString {"needed-grid"});
    QCOMPARE (evaluation.matches_.first ().rule_index_, 0);
    QCOMPARE (evaluation.matches_.first ().candidate_index_, 0);
    QCOMPARE (evaluation.matches_.first ().spans_.size (), 1);
  }

  Q_SLOT void generic_definitions_have_no_highlighting_action_state ()
  {
    DecodeRules::RuleDefinition rule;
    rule.id_ = "message-rule";
    rule.mode_ = DecodeRules::PatternMode::Advanced;
    rule.pattern_ = R"(\bPOTA\b)";

    auto const evaluation = DecodeRules::RuleSet {DecodeRules::RuleDefinitions {rule}}.evaluate ("CQ POTA");

    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.first ().rule_id_, QString {"message-rule"});
  }

  Q_SLOT void generic_rules_support_any_condition_logic ()
  {
    DecodeRules::RuleDefinition rule;
    rule.condition_logic_ = DecodeRules::ConditionLogic::Any;
    DecodeRules::Condition pota;
    pota.field_ = DecodeRules::Field::Message;
    pota.operator_ = DecodeRules::Operator::ContainsToken;
    pota.values_ << "POTA";
    DecodeRules::Condition sota;
    sota.field_ = DecodeRules::Field::Message;
    sota.operator_ = DecodeRules::Operator::ContainsToken;
    sota.values_ << "SOTA";
    rule.conditions_ << pota << sota;

    auto const evaluation = DecodeRules::RuleSet {DecodeRules::RuleDefinitions {rule}}.evaluate ("CQ SOTA");

    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.size (), 1);
  }

  Q_SLOT void structured_conditions_support_selected_field_regex_and_ranges ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC";
    context.has_snr_ = true;
    context.snr_ = -12.;
    HighlightingRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.dxcc_entity_ = "United States";
    call.has_dxcc_ = true;
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;

    HighlightingRules::Rule rule;
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    rule.color_ = HighlightingRules::Color::Blue;
    HighlightingRules::Condition entity;
    entity.field_ = HighlightingRules::Field::DXCCEntity;
    entity.operator_ = HighlightingRules::Operator::Regex;
    entity.values_ << R"(^United\s+States$)";
    HighlightingRules::Condition snr;
    snr.field_ = HighlightingRules::Field::SNR;
    snr.operator_ = HighlightingRules::Operator::Range;
    snr.minimum_ = -20.;
    snr.maximum_ = -10.;
    snr.has_minimum_ = true;
    snr.has_maximum_ = true;
    rule.conditions_ << entity << snr;

    auto const evaluation = HighlightingRules::RuleSet {{rule}}.evaluate (context);
    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().spans_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().spans_.first ().start_, 3);
  }



  Q_SLOT void contains_operator_matches_raw_substring ()
  {
    HighlightingRules::Rule rule;
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    rule.color_ = HighlightingRules::Color::Orange;
    HighlightingRules::Condition condition;
    condition.field_ = HighlightingRules::Field::Message;
    condition.operator_ = HighlightingRules::Operator::Contains;
    condition.values_ << "POTA";
    rule.conditions_ << condition;

    QVERIFY (HighlightingRules::RuleSet {{rule}}.evaluate ("CQ POTA K1ABC").matched_);
    QVERIFY (!HighlightingRules::RuleSet {{rule}}.evaluate ("CQ K1ABC").matched_);
  }

  Q_SLOT void sender_predicate_only_resolves_the_sender ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "W1AW K1ABC -10";
    for (QString const& call : {QString {"W1AW"}, QString {"K1ABC"}})
      {
        DecodeRules::CallCandidate candidate;
        candidate.full_callsign_ = candidate.callsign_ = call;
        candidate.is_target_ = call == "K1ABC";
        candidate.call_start_ = context.message_.indexOf (call);
        candidate.call_length_ = call.size ();
        context.calls_ << candidate;
      }
    QStringList looked_up;
    context.ignored_ = [&looked_up] (QString const& call) {looked_up << call; return true;};

    DecodeRules::Condition condition;
    condition.field_ = DecodeRules::Field::Ignored;
    condition.operator_ = DecodeRules::Operator::EqualsAny;
    condition.values_ << "true";
    condition.role_ = DecodeRules::CallRole::Target;
    DecodeRules::RuleDefinition rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    rule.conditions_ << condition;
    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate (context);
    QCOMPARE (evaluation.matches_.size (), 1);
    QCOMPARE (evaluation.matches_.first ().candidate_index_, 1);
    QCOMPARE (looked_up, QStringList {"K1ABC"});
  }

  Q_SLOT void fact_resolvers_report_presence_and_missing ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC";
    HighlightingRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.is_target_ = true;
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;
    context.worked_before_ = [] (QString const&, QString const&) { return true; };
    context.worked_today_ = [] (QString const&) { return false; };
    context.ignored_ = [] (QString const&) { return true; };

    HighlightingRules::Rule base;
    base.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition condition;
    condition.field_ = HighlightingRules::Field::WorkedBefore;
    condition.operator_ = HighlightingRules::Operator::IsPresent;
    condition.role_ = HighlightingRules::CallRole::Target;
    base.conditions_ << condition;

    QVERIFY (HighlightingRules::RuleSet {{base}}.evaluate (context).matched_);

    auto today = base;
    today.conditions_.first ().field_ = HighlightingRules::Field::WorkedToday;
    QVERIFY (HighlightingRules::RuleSet {{today}}.evaluate (context).matched_);

    auto ignored = base;
    ignored.conditions_.first ().field_ = HighlightingRules::Field::Ignored;
    QVERIFY (HighlightingRules::RuleSet {{ignored}}.evaluate (context).matched_);

    auto missing = base;
    missing.conditions_.first ().operator_ = HighlightingRules::Operator::IsMissing;
    QVERIFY (!HighlightingRules::RuleSet {{missing}}.evaluate (context).matched_);
  }

  Q_SLOT void country_name_and_payload_word_fields_resolve ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ POTA K1ABC";
    context.has_payload_word_ = true;
    context.payload_word_ = "POTA";
    HighlightingRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.is_target_ = true;
    call.call_start_ = 8;
    call.call_length_ = 5;
    context.calls_ << call;
    context.country_name_ = [] (QString const&) { return QString {"United States"}; };

    HighlightingRules::Rule country;
    country.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition name;
    name.field_ = HighlightingRules::Field::CountryName;
    name.operator_ = HighlightingRules::Operator::Contains;
    name.values_ << "States";
    name.role_ = HighlightingRules::CallRole::Target;
    country.conditions_ << name;
    QVERIFY (HighlightingRules::RuleSet {{country}}.evaluate (context).matched_);

    HighlightingRules::Rule word;
    word.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition payload;
    payload.field_ = HighlightingRules::Field::PayloadWord;
    payload.operator_ = HighlightingRules::Operator::StartsWith;
    payload.values_ << "POT";
    word.conditions_ << payload;
    QVERIFY (HighlightingRules::RuleSet {{word}}.evaluate (context).matched_);
  }

  Q_SLOT void bound_rule_round_trips_highlighting_actions ()
  {
    HighlightingRules::Rule rule;
    rule.name_ = "Portable";
    rule.pattern_ = "POTA";
    rule.color_ = HighlightingRules::Color::Blue;
    rule.wanted_ = true;

    auto const bound = HighlightingRules::bound_rule (rule);
    QCOMPARE (bound.actions_.size (), 2);
    QCOMPARE (bound.actions_.at (0).kind_, HighlightingRules::ActionKind::HighlightSpan);
    QCOMPARE (bound.actions_.at (1).kind_, HighlightingRules::ActionKind::Alert);

    auto const restored = HighlightingRules::highlighting_rule (bound);
    QVERIFY (restored == rule);
  }

  Q_SLOT void call_highlight_adapter_maps_matches_to_callsign ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ K1ABC";
    HighlightingRules::CallCandidate call;
    call.callsign_ = call.full_callsign_ = "K1ABC";
    call.is_target_ = true;
    call.call_start_ = 3;
    call.call_length_ = 5;
    context.calls_ << call;
    context.country_name_ = [] (QString const&) { return QString {"United States"}; };

    HighlightingRules::BoundRule rule;
    rule.mode_ = HighlightingRules::PatternMode::Structured;
    HighlightingRules::Condition condition;
    condition.field_ = HighlightingRules::Field::CountryName;
    condition.operator_ = HighlightingRules::Operator::Contains;
    condition.values_ << "United";
    condition.role_ = HighlightingRules::CallRole::Target;
    rule.conditions_ << condition;
    HighlightingRules::RuleAction action;
    action.kind_ = HighlightingRules::ActionKind::HighlightCall;
    action.background_ = QColor {115, 43, 245};
    action.foreground_ = QColor {255, 255, 255};
    rule.actions_ << action;

    HighlightingRules::BoundRules rules {rule};
    auto const evaluation = HighlightingRules::RuleSet {HighlightingRules::definitions_for (rules)}.evaluate (context);
    QVERIFY (evaluation.matched_);
    auto const highlighting = HighlightingRules::apply_call_highlights (rules, evaluation, context);
    QCOMPARE (highlighting.matches_.size (), 1);
    QCOMPARE (highlighting.matches_.first ().callsign_, QString {"K1ABC"});
    QCOMPARE (highlighting.matches_.first ().background_, QColor (115, 43, 245));
    QCOMPARE (highlighting.matches_.first ().foreground_, QColor (255, 255, 255));
  }







  Q_SLOT void disabled_rules_do_not_match_or_highlight ()
  {
    HighlightingRules::Rule rule;
    rule.pattern_ = "POTA";
    rule.mode_ = DecodeRules::PatternMode::Advanced;
    rule.color_ = DecodeRules::Color::Orange;
    rule.wanted_ = true;
    rule.enabled_ = false;

    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate ("CQ POTA");
    QVERIFY (!evaluation.matched_);
    QVERIFY (evaluation.matches_.isEmpty ());
    auto const highlighting = HighlightingRules::apply_highlighting ({rule}, evaluation);
    QVERIFY (!highlighting.wanted_);
    QVERIFY (highlighting.matches_.isEmpty ());

    rule.enabled_ = true;
    auto const enabled = DecodeRules::RuleSet {{rule}}.evaluate ("CQ POTA");
    QVERIFY (enabled.matched_);
    QVERIFY (HighlightingRules::apply_highlighting ({rule}, enabled).wanted_);
  }

  Q_SLOT void any_condition_logic_supports_mixed_call_and_message_fields ()
  {
    DecodeRules::RuleDefinition rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    rule.condition_logic_ = DecodeRules::ConditionLogic::Any;
    DecodeRules::Condition message;
    message.field_ = DecodeRules::Field::Message;
    message.operator_ = DecodeRules::Operator::ContainsToken;
    message.values_ << "CQ";
    DecodeRules::Condition call;
    call.field_ = DecodeRules::Field::Callsign;
    call.operator_ = DecodeRules::Operator::EqualsAny;
    call.values_ << "K1ABC";
    rule.conditions_ << message << call;

    DecodeRules::RuleSet rules {DecodeRules::RuleDefinitions {rule}};
    QVERIFY (rules.valid ());
    QVERIFY (rules.evaluate ("CQ K1ABC").matched_);
  }

  Q_SLOT void range_validation_rejects_invalid_bounds_and_fields ()
  {
    DecodeRules::RuleDefinition rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition range;
    range.field_ = DecodeRules::Field::SNR;
    range.operator_ = DecodeRules::Operator::Range;
    range.minimum_ = 5.;
    range.maximum_ = -5.;
    range.has_minimum_ = true;
    range.has_maximum_ = true;
    rule.conditions_ << range;

    QVERIFY (!DecodeRules::RuleSet {DecodeRules::RuleDefinitions {rule}}.valid ());

    auto non_numeric = rule;
    non_numeric.conditions_.first ().field_ = DecodeRules::Field::Message;
    QVERIFY (!DecodeRules::RuleSet {DecodeRules::RuleDefinitions {non_numeric}}.valid ());

    auto unbounded = rule;
    unbounded.conditions_.first ().has_minimum_ = false;
    unbounded.conditions_.first ().has_maximum_ = false;
    QVERIFY (!DecodeRules::RuleSet {DecodeRules::RuleDefinitions {unbounded}}.valid ());
  }

  Q_SLOT void range_matching_is_inclusive_and_supports_open_bounds ()
  {
    auto context_with_snr = [] (double snr) {
      DecodeRules::DecodeContext context;
      context.has_snr_ = true;
      context.snr_ = snr;
      return context;
    };
    auto matches = [&context_with_snr] (double snr, DecodeRules::Condition const& condition) {
      DecodeRules::RuleDefinition rule;
      rule.mode_ = DecodeRules::PatternMode::Structured;
      rule.conditions_ << condition;
      return DecodeRules::RuleSet {DecodeRules::RuleDefinitions {rule}}.evaluate (context_with_snr (snr)).matched_;
    };

    DecodeRules::Condition range;
    range.field_ = DecodeRules::Field::SNR;
    range.operator_ = DecodeRules::Operator::Range;
    range.minimum_ = -10.;
    range.maximum_ = 0.;
    range.has_minimum_ = true;
    range.has_maximum_ = true;

    QVERIFY (matches (-10., range));
    QVERIFY (matches (0., range));
    QVERIFY (!matches (-11., range));
    QVERIFY (!matches (1., range));

    auto minimum_only = range;
    minimum_only.has_maximum_ = false;
    QVERIFY (matches (100., minimum_only));
    QVERIFY (!matches (-11., minimum_only));

    auto maximum_only = range;
    maximum_only.has_minimum_ = false;
    QVERIFY (matches (-100., maximum_only));
    QVERIFY (!matches (1., maximum_only));
  }

  Q_SLOT void call_highlight_adapter_strips_wrappers_and_aggregates_alert ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ <K1ABC>";
    HighlightingRules::CallCandidate call;
    call.callsign_ = "K1ABC";
    call.full_callsign_ = "<K1ABC>";
    call.is_target_ = true;
    call.call_start_ = 3;
    call.call_length_ = 7;
    context.calls_ << call;
    context.ignored_ = [] (QString const&) { return true; };

    HighlightingRules::BoundRule rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition condition;
    condition.field_ = DecodeRules::Field::Ignored;
    condition.operator_ = DecodeRules::Operator::IsPresent;
    condition.role_ = DecodeRules::CallRole::Target;
    rule.conditions_ << condition;
    DecodeRules::RuleAction highlight;
    highlight.kind_ = DecodeRules::ActionKind::HighlightCall;
    highlight.background_ = QColor (1, 2, 3);
    DecodeRules::RuleAction alert;
    alert.kind_ = DecodeRules::ActionKind::Alert;
    alert.wanted_ = true;
    rule.actions_ << highlight << alert;

    DecodeRules::BoundRules rules {rule};
    auto const evaluation = DecodeRules::RuleSet {DecodeRules::definitions_for (rules)}.evaluate (context);
    QVERIFY (evaluation.matched_);
    auto const highlights = DecodeRules::apply_call_highlights (rules, evaluation, context);
    QCOMPARE (highlights.matches_.size (), 1);
    QCOMPARE (highlights.matches_.first ().callsign_, QString {"K1ABC"});
    QVERIFY (highlights.wanted_);
  }

  Q_SLOT void call_highlight_adapter_skips_context_only_matches ()
  {
    DecodeRules::DecodeContext context;
    context.message_ = "CQ POTA";

    HighlightingRules::BoundRule rule;
    rule.mode_ = DecodeRules::PatternMode::Structured;
    DecodeRules::Condition condition;
    condition.field_ = DecodeRules::Field::Message;
    condition.operator_ = DecodeRules::Operator::Contains;
    condition.values_ << "POTA";
    rule.conditions_ << condition;
    DecodeRules::RuleAction highlight;
    highlight.kind_ = DecodeRules::ActionKind::HighlightCall;
    highlight.background_ = QColor (1, 2, 3);
    DecodeRules::RuleAction alert;
    alert.kind_ = DecodeRules::ActionKind::Alert;
    alert.wanted_ = true;
    rule.actions_ << highlight << alert;

    DecodeRules::BoundRules rules {rule};
    auto const evaluation = DecodeRules::RuleSet {DecodeRules::definitions_for (rules)}.evaluate (context);
    QVERIFY (evaluation.matched_);
    QCOMPARE (evaluation.matches_.first ().candidate_index_, -1);
    auto const highlights = DecodeRules::apply_call_highlights (rules, evaluation, context);
    QVERIFY (highlights.matches_.isEmpty ());
    QVERIFY (highlights.wanted_);
  }

  Q_SLOT void alert_only_rules_survive_disabled_span_colors ()
  {
    HighlightingRules::Rule alert;
    alert.pattern_ = "POTA";
    alert.mode_ = DecodeRules::PatternMode::Advanced;
    alert.color_ = DecodeRules::Color::None;
    alert.wanted_ = true;

    auto const evaluation = DecodeRules::RuleSet {{alert}}.evaluate ("CQ POTA");
    QVERIFY (evaluation.matched_);
    auto const highlighting = HighlightingRules::apply_highlighting ({alert}, evaluation, false, false);
    QVERIFY (highlighting.wanted_);
    QVERIFY (highlighting.matches_.isEmpty ());

    HighlightingRules::Rule blue;
    blue.pattern_ = "POTA";
    blue.mode_ = DecodeRules::PatternMode::Advanced;
    blue.color_ = DecodeRules::Color::Blue;
    blue.wanted_ = true;
    auto const blue_evaluation = DecodeRules::RuleSet {{blue}}.evaluate ("CQ POTA");
    auto const blue_highlighting = HighlightingRules::apply_highlighting ({blue}, blue_evaluation, true, false);
    QVERIFY (!blue_highlighting.wanted_);
    QVERIFY (blue_highlighting.matches_.isEmpty ());
  }
};

QTEST_GUILESS_MAIN (TestHighlightingRules);

#include "test_highlighting_rules.moc"
