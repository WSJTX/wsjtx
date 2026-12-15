#include <QtTest>

#include "DecodeContextBuilder.hpp"
#include "DecodeOperatingContext.hpp"
#include "DecodeObservations.hpp"
#include "DecodeRuleSettings.hpp"
#include "DecodedGridHistory.hpp"
#include "Decoder/decodedtext.h"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () {return 0;}

class TestDecodeContextBuilder final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void absolute_dt_uses_inclusive_decimal_bounds ()
  {
    using namespace DecodeRules;
    PolicyRule rule;
    rule.definition_.id_ = "timing";
    rule.definition_.name_ = "Timing";
    rule.definition_.mode_ = PatternMode::Structured;
    Condition dt;
    dt.field_ = Field::AbsoluteDT;
    dt.operator_ = Operator::Range;
    dt.has_minimum_ = dt.has_maximum_ = true;
    rule.actions_ = {{"hide", PolicyActionKind::SuppressVisibility, ActionScope::Decode, "band-activity", {}}};
    auto const context = [] (QString const& value) {
      return build_context (DecodedText {"123456 -10" + value.rightJustified (5) + " 1000 ~  CQ K1ABC FN42"}, {});
    };
    for (auto const boundary : {0., 0.2, 0.7})
      {
        dt.minimum_ = dt.maximum_ = boundary;
        rule.definition_.expression_ = {Expression::Kind::All, {}, {{Expression::Kind::Predicate, dt, {}}}};
        auto const settings = decode_rule_settings (encode_rule_settings ({rule}));
        QVERIFY (settings.policy);
        for (auto const sign : {-1., 1.})
          {
            auto const sample = context (QString::number (sign * boundary, 'f', 1));
            QVERIFY (sample.has_dt_);
            QVERIFY (sample.dt_ == sign * boundary);
            QCOMPARE (settings.policy->evaluate (sample).decisions_.size (), 1);
            for (auto const delta : {-0.01, 0.01})
              QVERIFY (settings.policy->evaluate (context (QString::number (sign * (boundary + delta), 'f', 2))).decisions_.isEmpty ());
          }
        for (auto const value : {"nan", "inf", "bad"})
          {
            auto const invalid = context (value);
            QVERIFY (!invalid.has_dt_);
            QVERIFY (settings.policy->evaluate (invalid).decisions_.isEmpty ());
          }
      }
  }

  void legacy_highlighting_uses_the_parsed_grid ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  K1ABC W9XYZ RR73"};
    auto const context = DecodeRules::build_context (decoded, {});
    QCOMPARE (context.legacy_sender_, QString {"W9XYZ"});
    QVERIFY (context.legacy_exchange_.isEmpty ());
    QVERIFY (context.calls_.last ().grid_.isEmpty ());
    auto const rules = DecodeRules::parseLegacyEntries ("RR73,", DecodeRules::Color::Orange);
    auto const result = DecodeRules::RuleSet {DecodeRules::definitions_for (rules)}.evaluate (context);
    QVERIFY (!result.matched_);

    QString const payload {"CQ POTA PA3XYZ/P FN42"};
    DecodedText grid {QString {"123456 -10  0.2 1000 ~  "} + payload};
    auto const grid_context = DecodeRules::build_context (grid, {});
    QCOMPARE (grid.message (), payload);
    QCOMPARE (grid_context.message_, payload);
    QCOMPARE (grid_context.calls_.size (), 1);
    auto const& sender = grid_context.calls_.first ();
    QVERIFY (sender.is_target_);
    QCOMPARE (sender.full_callsign_, QString {"PA3XYZ/P"});
    QCOMPARE (sender.grid_, QString {"FN42"});
    DecodedText directed {"123456 -10  0.2 1000 ~  K1ABC W9XYZ FN42"};
    auto const entries = DecodeRules::parseLegacyEntries ("FN42,", DecodeRules::Color::Orange);
    DecodeRules::RuleSet const grid_rules {DecodeRules::definitions_for (entries)};
    for (auto const& reception : {DecodeRules::build_context (directed, {}), grid_context})
      {
        QCOMPARE (reception.legacy_exchange_, QString {"FN42"});
        auto const result = grid_rules.evaluate (reception);
        QVERIFY (result.matched_);
        QCOMPARE (result.matches_.first ().spans_.size (), 1);
        auto const span = result.matches_.first ().spans_.first ();
        QCOMPARE (reception.message_.mid (span.start_, span.length_), QString {"FN42"});
      }

    DecodedText suffix {"123456 -10  0.2 1000 ~  EW9XYZ W9XYZ -10"};
    auto const suffix_context = DecodeRules::build_context (suffix, {});
    QCOMPARE (suffix_context.calls_.size (), 2);
    QCOMPARE (suffix_context.calls_.at (1).call_start_, 7);
    QVERIFY (suffix_context.calls_.at (1).is_target_);

    DecodedText embedded_cr {"123456 -10  0.2 1000 ~  K1ABC W9XYZ -10\rEXTRA"};
    QCOMPARE (embedded_cr.message (), QString {"K1ABC W9XYZ -10"});
  }

  void retained_playback_after_monitoring_resumes_cannot_seed_live_grids ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ K1ABC FN42"};
    DecodeOperatingContext playback;
    playback.mode = "FT8";
    playback.band = "20m";
    playback.periodFrequency = 14074000;
    playback.sequenceStart = QDateTime {QDate {2026, 11, 6}, QTime {12, 0}, Qt::UTC};
    playback.trPeriod = 15;
    playback.diskData = true;
    playback.captureReceivedSamples (14 * 12000);
    auto live = playback;
    live.diskData = false;
    live.sequenceStart = live.sequenceStart.addSecs (15);
    auto const retained = live.withRetainedReception (playback);
    DecodeRules::ContextInputs inputs;
    inputs.receiver_id_ = "receiver";
    inputs.session_id_ = "session";
    inputs.evaluation_utc_ = live.sequenceStart.addSecs (1);
    auto observation = DecodeRules::build_observation (decoded, retained, inputs);
    QVERIFY (observation.playback_);
    DecodeRules::RecentObservationStore recent;
    recent.enrich (observation);
    QCOMPARE (recent.size (), 0);
    auto const full = DecodeRules::build_context (decoded, retained, {}, AD1CCty::EntityView::DXCC, inputs);
    QVERIFY (full.playback_);
    QVERIFY (!full.calls_.first ().grid_.isEmpty ());
    DecodedGridHistory legacy;
    if (!retained.diskData) legacy.observe (decoded);
    QVERIFY (legacy.lookup ("K1ABC").isEmpty ());

    live.captureReceivedSamples (12000);
    auto live_observation = DecodeRules::build_observation (decoded, live, inputs);
    recent.enrich (live_observation);
    QCOMPARE (recent.size (), 1);
  }

  void observation_identity_and_live_subdivision_are_explicit ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ K1ABC FN42"};
    DecodeOperatingContext operating;
    operating.mode = "FT8";
    operating.sequenceStart = QDateTime {QDate {2026, 11, 6}, QTime {12, 34, 56}, Qt::UTC};
    operating.captureReceivedSamples (12000 * 4);
    DecodeRules::ContextInputs inputs;
    inputs.receiver_id_ = "receiver";
    inputs.session_id_ = "session";
    inputs.evaluation_utc_ = operating.sequenceStart.addSecs (5);
    auto first = DecodeRules::build_context (decoded, operating, {}, AD1CCty::EntityView::DXCC, inputs);
    QVERIFY (!first.calls_.first ().subdivision_.valid ());
    QVERIFY (!first.observation_id_.isEmpty ());
    QCOMPARE (first.reception_utc_, operating.sequenceStart);
    QCOMPARE (first.observation_utc_, operating.receptionEnd);
    QCOMPARE (first.evaluation_utc_, inputs.evaluation_utc_);
    QCOMPARE (first.calls_.first ().provenance_.value (DecodeRules::Field::ReportedGrid).precision_, 4);
    inputs.evaluation_utc_ = inputs.evaluation_utc_.addSecs (20);
    inputs.subdivision_ = [] (QString const& call) {
      return call == "K1ABC" ? DecodeRules::SubdivisionKey {291, "MA"} : DecodeRules::SubdivisionKey {};
    };
    inputs.subdivision_source_ = "live-location-fixture";
    auto repeated = DecodeRules::build_context (decoded, operating, {}, AD1CCty::EntityView::DXCC, inputs);
    QCOMPARE (repeated.observation_id_, first.observation_id_);
    QCOMPARE (repeated.reception_utc_, first.reception_utc_);
    QCOMPARE (repeated.observation_utc_, first.observation_utc_);
    auto later_capture = operating;
    later_capture.captureReceivedSamples (12000 * 5);
    auto const later = DecodeRules::build_context (decoded, later_capture, {}, AD1CCty::EntityView::DXCC, inputs);
    QVERIFY (later.observation_id_ != first.observation_id_);
    QCOMPARE (repeated.calls_.first ().subdivision_.key (), QString {"291:MA"});
    operating.diskData = true;
    QVERIFY (DecodeRules::build_context (decoded, operating).playback_);
  }

  void observation_ingestion_uses_only_trusted_sender_metadata ()
  {
    DecodeOperatingContext operating;
    operating.mode = "FST4";
    operating.sequenceStart = QDateTime {QDate {2026, 11, 6}, QTime {12, 0}, Qt::UTC};
    operating.trPeriod = 1800;
    operating.captureReceivedSamples (1795 * 12000);
    DecodeRules::ContextInputs inputs;
    inputs.receiver_id_ = "receiver";
    inputs.session_id_ = "session";
    inputs.evaluation_utc_ = operating.sequenceStart.addSecs (1800);
    DecodedText trusted {"123456 -10  0.2 1000 ~  CQ K1ABC FN42"};
    auto const observation = DecodeRules::build_observation (trusted, operating, inputs);
    auto const full = DecodeRules::build_context (trusted, operating, {}, AD1CCty::EntityView::DXCC, inputs);
    QCOMPARE (observation.calls_.size (), 1);
    QCOMPARE (observation.calls_.first ().full_callsign_, full.calls_.first ().full_callsign_);
    QCOMPARE (observation.observation_id_, full.observation_id_);
    QCOMPARE (observation.observation_utc_, operating.receptionEnd);
    DecodedText suspect {QString {"123456 -10  0.2 1000 ~  "} + QString {"CQ K1ABC FN42"}.leftJustified (36, ' ') + "?"};
    QVERIFY (suspect.isLowConfidence ());
    QVERIFY (DecodeRules::build_observation (suspect, operating, inputs).calls_.isEmpty ());
    auto const suspect_full = DecodeRules::build_context (suspect, operating, {}, AD1CCty::EntityView::DXCC, inputs);
    QVERIFY (suspect_full.low_confidence_);
    QVERIFY (!suspect_full.calls_.first ().grid_.isEmpty ());
    DecodedText nonstandard {"123456 -10  0.2 1000 ~  CQ K1ABC FN42 EXTRA"};
    QVERIFY (!nonstandard.isStandardMessage ());
    QVERIFY (DecodeRules::build_observation (nonstandard, operating, inputs).calls_.isEmpty ());

    DecodedText no_grid {"123456 -10  0.2 1000 ~  W2XYZ K1ABC -10"};
    auto const follow_up = DecodeRules::build_observation (no_grid, operating, inputs);
    QCOMPARE (follow_up.calls_.size (), 1);
    QCOMPARE (follow_up.calls_.first ().full_callsign_, QString {"K1ABC"});
    QVERIFY (follow_up.calls_.first ().grid_.isEmpty ());
    QVERIFY (!follow_up.calls_.first ().provenance_.contains (DecodeRules::Field::Grid));
  }

  void captured_operating_facts ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ K1ABC FN42"};
    DecodeOperatingContext operating;
    operating.mode = "FT8";
    operating.band = "20m";
    operating.periodFrequency = 14074000;
    auto const context = DecodeRules::build_context (decoded, operating);
    QCOMPARE (context.mode_, QString {"FT8"});
    QCOMPARE (context.band_, QString {"20m"});
    QCOMPARE (context.rf_frequency_hz_, qint64 {14075000});
    QVERIFY (context.has_rf_frequency_);
    QCOMPARE (context.calls_.size (), 1);
    auto const& call = context.calls_.first ();
    QCOMPARE (call.full_callsign_, QString {"K1ABC"});
    QCOMPARE (call.grid_, QString {"FN42"});
    QVERIFY (call.is_cq_ && call.is_target_);
    QCOMPARE (call.provenance_.value (DecodeRules::Field::Grid).source_, DecodeRules::FactSource::Decode);
    QCOMPARE (context.provenance_.value (DecodeRules::Field::Band).source_, DecodeRules::FactSource::OperatingContext);
  }

  void parsed_receive_conditions_data ()
  {
    QTest::addColumn<QString> ("payload");
    QTest::addColumn<int> ("calling_cq");
    QTest::addColumn<QString> ("designator");
    QTest::addColumn<int> ("addressed");
    QTest::addColumn<int> ("finishing");
    QTest::newRow ("plain-cq") << "CQ W1AW FN31" << 1 << "" << 0 << 0;
    QTest::newRow ("directed-cq") << "CQ POTA PA3XYZ/P FN42" << 1 << "POTA" << 0 << 0;
    QTest::newRow ("compact-cq") << "CQDX W1AW FN31" << 1 << "DX" << 0 << 0;
    QTest::newRow ("unresolved-cq-sender") << "CQ <...> FN31" << 1 << "" << 0 << 0;
    QTest::newRow ("compound-recipient") << "<K1ABC/P> W1AW 73" << 0 << "" << 1 << 1;
    QTest::newRow ("other-suffix") << "K1ABC/M W1AW -10" << 0 << "" << 0 << 0;
    QTest::newRow ("base-recipient") << "K1ABC W1AW RR73" << 0 << "" << 1 << 1;
    QTest::newRow ("unresolved-sender") << "K1ABC <...> RR73" << 0 << "" << 1 << 1;
    QTest::newRow ("unresolved-recipient") << "<...> W1AW RR73" << 0 << "" << -1 << 1;
    QTest::newRow ("dual-acknowledged-recipient") << "<K1ABC> RR73; W2XX <W1AW> -10" << 0 << "" << 1 << 1;
    QTest::newRow ("dual-report-recipient") << "<...> RR73; K1ABC <W1AW> -10" << 0 << "" << 1 << 1;
    QTest::newRow ("other-directed-message") << "W2XX W1AW R-10" << 0 << "" << 0 << 0;
    QTest::newRow ("free-text") << "TNX 73" << 0 << "" << -1 << 0;
    QTest::newRow ("malformed-recipient") << "<K1ABC W1AW -10" << -1 << "" << -1 << -1;
  }

  void parsed_receive_conditions ()
  {
    QFETCH (QString, payload);
    QFETCH (int, calling_cq);
    QFETCH (QString, designator);
    QFETCH (int, addressed);
    QFETCH (int, finishing);
    DecodedText decoded {QString {"123456 -10 -0.2 1000 ~  "} + payload};
    DecodeOperatingContext operating;
    operating.myCall = "K1ABC/P";
    auto const context = DecodeRules::build_context (decoded, operating);
    auto const state = [] (std::optional<bool> value) {return value ? static_cast<int> (*value) : -1;};
    QCOMPARE (state (context.calling_cq_), calling_cq);
    QCOMPARE (context.cq_designator_, designator);
    QCOMPARE (state (context.addressed_to_me_), addressed);
    QCOMPARE (state (context.finishing_qso_), finishing);
    QCOMPARE (DecodeRules::addressed_to_operator (decoded, operating.myCall), addressed == 1);
  }

  void retained_receive_identity_keeps_original_call_and_grid ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  K1ABC W1AW -10"};
    DecodeOperatingContext received;
    received.mode = "FT8";
    received.myCall = "K1ABC";
    received.myGrid = "FN31";
    auto changed = received;
    changed.myCall = "K2ABC";
    changed.myGrid = "EM12";
    auto const current = DecodeRules::build_context (decoded, changed);
    QVERIFY (current.addressed_to_me_ == false);
    QCOMPARE (current.operator_grid_, QString {"EM12"});
    auto const retained = DecodeRules::build_context (decoded, changed.withRetainedReception (received));
    QVERIFY (retained.addressed_to_me_ == true);
    QCOMPARE (retained.operator_grid_, QString {"FN31"});
    auto const unknown = DecodeRules::build_context (decoded, changed.withRetainedReception ({}));
    QVERIFY (!unknown.addressed_to_me_.has_value ());
    QVERIFY (unknown.operator_grid_.isEmpty ());
  }

  void captured_history_mode_preserves_adif_submode ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ K1ABC FN42"};
    DecodeOperatingContext operating;
    operating.mode = "FT4";
    auto const context = DecodeRules::build_context (decoded, operating);
    QCOMPARE (context.mode_, QString {"FT4"});
    DecodeRules::HistoryQuery query, resolved;
    query.mode_selector_.kind_ = DecodeRules::ScopeSelector::Kind::CurrentReception;
    QVERIFY (DecodeRules::resolve_history_query (query, context, &resolved));
    QCOMPARE (resolved.mode_, QString {"MFSK"});
    QCOMPARE (resolved.submode_, QString {"FT4"});
  }

  void repeated_callsign_uses_sender_position ()
  {
    using namespace DecodeRules;
    auto const entries = parseLegacyEntries ("K1ABC,", Color::Orange);
    RuleSet const rules {definitions_for (entries)};
    struct Example {QString payload; int sender_start;};
    for (auto const& sample : {Example {"K1ABC K1ABC FN31", 6}, Example {"<K1ABC>  K1ABC FN31", 7},
                               Example {"K1ABC RR73; W2XX <K1ABC> -10", 17}, Example {"K1ABC K1ABC K1ABC", 6}})
      {
        DecodedText const decoded {QString {"123456 -10  0.2 1000 ~  "} + sample.payload};
        auto const context = build_context (decoded, {});
        int targets = 0;
        for (auto const& call : context.calls_)
          {
            if (call.is_target_) ++targets;
            QCOMPARE (call.is_target_, call.call_start_ == sample.sender_start);
            if (!call.is_target_) QVERIFY (call.grid_.isEmpty ());
            else QCOMPARE (call.grid_, decoded.fields ().grid);
          }
        QCOMPARE (targets, 1);
        auto const result = rules.evaluate (context);
        QCOMPARE (result.matches_.size (), 1);
        auto const& spans = result.matches_.first ().spans_;
        QCOMPARE (spans.size (), 1);
        QCOMPARE (spans.first ().start_, sample.sender_start);
      }
  }

  void grid_belongs_to_sender ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  W1AW K1ABC FN42"};
    auto const context = DecodeRules::build_context (decoded, {});
    QCOMPARE (context.calls_.size (), 2);
    QCOMPARE (context.calls_.at (0).full_callsign_, QString {"W1AW"});
    QVERIFY (context.calls_.at (0).grid_.isEmpty ());
    QCOMPARE (context.calls_.at (1).grid_, QString {"FN42"});
    QVERIFY (!context.has_rf_frequency_);
  }

  void entity_view_does_not_change_dxcc_facts ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ GM1ABC IO99"};
    int lookups = 0;
    auto geography = [&lookups] (QString const&) {
      ++lookups;
      AD1CCty::Record record;
      record.dxcc = {"Scotland", "Scotland", "GM", false};
      record.wae = {"Shetland Islands", "Shetland", "*GM/s", true};
      record.continent = AD1CCty::Continent::EU;
      record.CQ_zone = 14;
      record.ITU_zone = 27;
      return record;
    };
    auto const context = DecodeRules::build_context (decoded, {}, geography, AD1CCty::EntityView::WAE);
    QCOMPARE (lookups, 1);
    QCOMPARE (context.calls_.first ().dxcc_entity_, QString {"Scotland"});
    QCOMPARE (context.calls_.first ().dxcc_identity_.namespace_, DecodeRules::EntityKey::Namespace::CTYPrimaryPrefix);
    QCOMPARE (context.calls_.first ().dxcc_identity_.value_, QString {"GM"});
    QCOMPARE (context.country_name_ ("GM1ABC"), QString {"Shetland"});
    QCOMPARE (lookups, 1);
    QCOMPARE (context.calls_.first ().provenance_.value (DecodeRules::Field::DXCCEntity).source_, DecodeRules::FactSource::EntityDatabase);

    DecodeRules::ContextInputs inputs;
    inputs.lazy_geography_ = true;
    auto const lazy = DecodeRules::build_context (decoded, {}, geography, AD1CCty::EntityView::WAE, inputs);
    QCOMPARE (lookups, 1);
    auto candidate = lazy.calls_.first ();
    lazy.geography_ (candidate);
    QCOMPARE (candidate.dxcc_identity_.key (), context.calls_.first ().dxcc_identity_.key ());
    QCOMPARE (lookups, 2);
  }

  void unknown_dxcc_is_not_replaced_with_wae ()
  {
    DecodedText decoded {"123456 -10  0.2 1000 ~  CQ GM1ABC IO99"};
    auto const context = DecodeRules::build_context (decoded, {}, [] (QString const&) {
      AD1CCty::Record record;
      record.wae = {"Shetland Islands", "Shetland", "*GM/s", true};
      record.continent = AD1CCty::Continent::EU;
      record.CQ_zone = 14;
      record.ITU_zone = 27;
      return record;
    });
    QVERIFY (!context.calls_.first ().has_dxcc_);
    QVERIFY (context.calls_.first ().dxcc_entity_.isEmpty ());

    DecodeRules::RuleDefinition rule;
    rule.id_ = "wae-geography-without-dxcc";
    rule.mode_ = DecodeRules::PatternMode::Structured;
    auto require_value = [&rule] (DecodeRules::Field field, QString const& value) {
      DecodeRules::Condition condition;
      condition.field_ = field;
      condition.operator_ = DecodeRules::Operator::EqualsAny;
      condition.values_ << value;
      rule.conditions_ << condition;
    };
    require_value (DecodeRules::Field::Continent, "EU");
    require_value (DecodeRules::Field::CQZone, "14");
    require_value (DecodeRules::Field::ITUZone, "27");
    DecodeRules::Condition missing_dxcc;
    missing_dxcc.field_ = DecodeRules::Field::DXCCEntity;
    missing_dxcc.operator_ = DecodeRules::Operator::IsMissing;
    rule.conditions_ << missing_dxcc;
    DecodeRules::RuleSet rules {{rule}};
    QVERIFY (rules.valid ());
    QVERIFY (rules.evaluate (context).matched_);
  }
};

QTEST_GUILESS_MAIN (TestDecodeContextBuilder)
#include "test_decode_context_builder.moc"
