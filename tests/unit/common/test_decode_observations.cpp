#include <QtTest>

#include "DecodeObservations.hpp"

using namespace DecodeRules;

namespace
{
  QDateTime epoch ()
  {
    return QDateTime {QDate {2026, 11, 6}, QTime {12, 0}, Qt::UTC};
  }

  DecodeContext observation (QString const& call, QString const& grid, qint64 offset_ms = 0)
  {
    DecodeContext context;
    context.receiver_id_ = "receiver";
    context.session_id_ = "session";
    context.observation_id_ = QString::number (offset_ms);
    context.receive_period_id_ = QString::number (offset_ms);
    context.reception_utc_ = epoch ().addMSecs (offset_ms);
    context.observation_utc_ = context.reception_utc_;
    context.evaluation_utc_ = context.reception_utc_;
    context.has_standard_message_ = context.standard_message_ = true;
    CallCandidate candidate;
    candidate.full_callsign_ = call;
    candidate.callsign_ = call.section ('/', 0, 0);
    candidate.grid_ = grid;
    candidate.is_target_ = true;
    if (!grid.isEmpty ()) candidate.provenance_[Field::Grid] = {FactSource::Decode, {}};
    context.calls_ << candidate;
    return context;
  }
}

class TestDecodeObservations final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void missing_grid_reuses_only_recent_fact ()
  {
    RecentObservationStore store;
    auto first = observation ("K1ABC", "FN42AA");
    store.enrich (first);
    auto next = observation ("k1abc", {}, 15000);
    store.enrich (next);
    auto const& candidate = next.calls_.first ();
    QVERIFY (candidate.grid_.isEmpty ());
    QCOMPARE (candidate.recent_grid_, QString {"FN42AA"});
    QCOMPARE (candidate.recent_grid_provenance_.source_, FactSource::RecentDecode);
    QCOMPARE (candidate.recent_grid_provenance_.observed_at_, epoch ());
    QCOMPARE (candidate.recent_grid_provenance_.precision_, 6);
    QVERIFY (candidate.recent_grid_provenance_.source_id_.contains ("session"));
    QCOMPARE (store.size (), 1);
  }

  void portable_calls_receivers_and_sessions_are_distinct ()
  {
    RecentObservationStore store;
    auto first = observation ("K1ABC/P", "FN42");
    store.enrich (first);
    auto base = observation ("K1ABC", {}, 1000);
    store.enrich (base);
    QVERIFY (base.calls_.first ().recent_grid_.isEmpty ());
    auto other = observation ("K1ABC/P", {}, 1000);
    other.receiver_id_ = "other receiver";
    store.enrich (other);
    QVERIFY (other.calls_.first ().recent_grid_.isEmpty ());
    other.receiver_id_ = "receiver";
    other.session_id_ = "other session";
    store.enrich (other);
    QVERIFY (other.calls_.first ().recent_grid_.isEmpty ());
    auto original = observation ("K1ABC/P", {}, 1000);
    store.enrich (original);
    QCOMPARE (original.calls_.first ().recent_grid_, QString {"FN42"});
  }

  void moving_and_coarser_reports_replace_previous_precision ()
  {
    RecentObservationStore store;
    auto initial = observation ("K1ABC", "FN42AA");
    store.enrich (initial);
    auto coarse = observation ("K1ABC", "FN42", 15000);
    store.enrich (coarse);
    QCOMPARE (coarse.calls_.first ().recent_grid_, QString {"FN42"});
    QCOMPARE (coarse.calls_.first ().recent_grid_provenance_.precision_, 4);
    auto moved = observation ("K1ABC", "EM12BB", 30000);
    store.enrich (moved);
    auto next = observation ("K1ABC", {}, 45000);
    store.enrich (next);
    QCOMPARE (next.calls_.first ().recent_grid_, QString {"EM12BB"});
  }

  void equal_time_reports_cannot_retain_disputed_precision ()
  {
    RecentObservationStore store;
    auto first = observation ("K1ABC", "FN42AA");
    store.enrich (first);
    auto coarse = observation ("K1ABC", "FN42");
    coarse.observation_id_ = "coarse";
    store.enrich (coarse);
    QCOMPARE (coarse.calls_.first ().recent_grid_, QString {"FN42"});
    store.enrich (first);
    QCOMPARE (first.calls_.first ().recent_grid_, QString {"FN42"});
    auto conflict = observation ("K1ABC", "EM12");
    conflict.observation_id_ = "conflict";
    store.enrich (conflict);
    QVERIFY (conflict.calls_.first ().recent_grid_.isEmpty ());
    store.enrich (first);
    QVERIFY (first.calls_.first ().recent_grid_.isEmpty ());
    auto newer = observation ("K1ABC", "EM12", 15000);
    store.enrich (newer);
    QCOMPARE (newer.calls_.first ().recent_grid_, QString {"EM12"});
  }

  void out_of_order_and_duplicate_observations_do_not_refresh ()
  {
    RecentObservationStore store;
    auto newer = observation ("K1ABC", "EM12", 30000);
    store.enrich (newer);
    auto older = observation ("K1ABC", "FN42AA", 15000);
    older.evaluation_utc_ = epoch ().addSecs (45);
    store.enrich (older);
    QVERIFY (older.calls_.first ().recent_grid_.isEmpty ());
    auto older_without_grid = observation ("K1ABC", {}, 15000);
    older_without_grid.evaluation_utc_ = epoch ().addSecs (45);
    store.enrich (older_without_grid);
    QVERIFY (older_without_grid.calls_.first ().recent_grid_.isEmpty ());
    newer.evaluation_utc_ = epoch ().addSecs (60);
    store.enrich (newer);
    QCOMPARE (newer.calls_.first ().recent_grid_provenance_.observed_at_, epoch ().addSecs (30));
    newer.reception_utc_ = epoch ().addSecs (60);
    newer.observation_utc_ = newer.reception_utc_;
    store.enrich (newer);
    QCOMPARE (newer.calls_.first ().recent_grid_provenance_.observed_at_, epoch ().addSecs (30));
    auto next = observation ("K1ABC", {}, 631000);
    store.enrich (next);
    QVERIFY (next.calls_.first ().recent_grid_.isEmpty ());
    QCOMPARE (store.size (), 0);
  }

  void expiration_uses_injected_evaluation_clock ()
  {
    RecentObservationStore store;
    auto initial = observation ("K1ABC", "FN42");
    store.enrich (initial);
    auto boundary = observation ("K1ABC", {}, 600000);
    store.enrich (boundary);
    QCOMPARE (boundary.calls_.first ().recent_grid_, QString {"FN42"});
    auto expired = observation ("K1ABC", {}, 600001);
    store.enrich (expired);
    QVERIFY (expired.calls_.first ().recent_grid_.isEmpty ());
    QCOMPARE (store.size (), 0);
  }

  void long_periods_age_from_captured_sample_completion ()
  {
    RecentObservationStore store;
    auto long_period = observation ("K1ABC", "FN42");
    long_period.observation_utc_ = epoch ().addSecs (1795);
    long_period.evaluation_utc_ = epoch ().addSecs (1800);
    store.enrich (long_period);
    QCOMPARE (store.size (), 1);
    QCOMPARE (long_period.calls_.first ().recent_grid_provenance_.observed_at_, long_period.observation_utc_);
    auto next = observation ("K1ABC", {}, 1810000);
    store.enrich (next);
    QCOMPARE (next.calls_.first ().recent_grid_, QString {"FN42"});
    long_period.evaluation_utc_ = epoch ().addSecs (2400);
    store.enrich (long_period);
    QCOMPARE (store.size (), 0);
  }

  void untrusted_reports_cannot_seed_or_replace_locations ()
  {
    RecentObservationStore store;
    auto suspect = observation ("K1ABC", "FN42");
    suspect.low_confidence_ = true;
    store.enrich (suspect);
    QCOMPARE (store.size (), 0);
    suspect.low_confidence_ = false;
    suspect.standard_message_ = false;
    store.enrich (suspect);
    QCOMPARE (store.size (), 0);
    auto trusted = observation ("K1ABC", "EM12");
    store.enrich (trusted);
    suspect.observation_utc_ = suspect.evaluation_utc_ = epoch ().addSecs (15);
    store.enrich (suspect);
    auto next = observation ("K1ABC", {}, 30000);
    store.enrich (next);
    QCOMPARE (next.calls_.first ().recent_grid_, QString {"EM12"});
    QCOMPARE (next.calls_.first ().recent_grid_provenance_.observed_at_, epoch ());
  }

  void rejects_future_expired_unidentified_and_nondecoded_evidence ()
  {
    RecentObservationStore store;
    auto future = observation ("K1ABC", "FN42", 1000);
    future.evaluation_utc_ = epoch ();
    store.enrich (future);
    QCOMPARE (store.size (), 0);
    auto expired = observation ("K1ABC", "FN42");
    expired.evaluation_utc_ = epoch ().addSecs (601);
    store.enrich (expired);
    QCOMPARE (store.size (), 0);
    for (int missing = 0; missing < 6; ++missing)
      {
        auto context = observation ("K1ABC", "FN42");
        if (missing == 0) context.observation_id_.clear ();
        if (missing == 1) context.receiver_id_.clear ();
        if (missing == 2) context.session_id_.clear ();
        if (missing == 3) context.receive_period_id_.clear ();
        if (missing == 4) context.reception_utc_ = {};
        if (missing == 5) context.evaluation_utc_ = {};
        store.enrich (context);
        QCOMPARE (store.size (), 0);
      }
    auto historical = observation ("K1ABC", "FN42");
    historical.calls_.first ().provenance_[Field::Grid].source_ = FactSource::Logbook;
    store.enrich (historical);
    QCOMPARE (store.size (), 0);
    auto destination = observation ("K1ABC", "FN42");
    destination.calls_.first ().is_target_ = false;
    store.enrich (destination);
    QCOMPARE (store.size (), 0);
    auto invalid = observation ("K1ABC", "ZZ99");
    store.enrich (invalid);
    QCOMPARE (store.size (), 0);
  }

  void remembered_values_never_feed_back_into_store ()
  {
    RecentObservationStore store;
    auto initial = observation ("K1ABC", "FN42");
    store.enrich (initial);
    auto remembered = observation ("K1ABC", {}, 590000);
    store.enrich (remembered);
    QCOMPARE (remembered.calls_.first ().recent_grid_, QString {"FN42"});
    store.enrich (remembered);
    remembered.evaluation_utc_ = epoch ().addSecs (601);
    store.enrich (remembered);
    QVERIFY (remembered.calls_.first ().recent_grid_.isEmpty ());
    QCOMPARE (store.size (), 0);
  }

  void eviction_discards_expired_then_oldest_station ()
  {
    RecentObservationStore store;
    for (int i = 0; i < RecentObservationStore::maximum_stations; ++i)
      {
        auto context = observation (QStringLiteral ("K%1ABC").arg (i), "FN42", i);
        store.enrich (context);
      }
    QCOMPARE (store.size (), RecentObservationStore::maximum_stations);
    auto extra = observation ("W1AW", "EM12", 5000);
    store.enrich (extra);
    QCOMPARE (store.size (), RecentObservationStore::maximum_stations);
    auto oldest = observation ("K0ABC", {}, 6000);
    store.enrich (oldest);
    QVERIFY (oldest.calls_.first ().recent_grid_.isEmpty ());
    auto second = observation ("K1ABC", {}, 6000);
    store.enrich (second);
    QCOMPARE (second.calls_.first ().recent_grid_, QString {"FN42"});
    auto expire = observation ("W1AW", {}, 604500);
    store.enrich (expire);
    QCOMPARE (store.size (), 1);
    QCOMPARE (expire.calls_.first ().recent_grid_, QString {"EM12"});
  }

  void playback_and_session_reset_do_not_seed_live_history ()
  {
    RecentObservationStore store;
    auto first = observation ("K1ABC", "FN42");
    store.enrich (first);
    auto replay = observation ("K1ABC", "EM12", 15000);
    replay.playback_ = true;
    store.enrich (replay);
    QVERIFY (replay.calls_.first ().recent_grid_.isEmpty ());
    auto live = observation ("K1ABC", {}, 30000);
    store.enrich (live);
    QCOMPARE (live.calls_.first ().recent_grid_, QString {"FN42"});
    store.clear ();
    QCOMPARE (store.size (), 0);
    store.enrich (live);
    QVERIFY (live.calls_.first ().recent_grid_.isEmpty ());
    auto replay_only = observation ("W1AW", "EM12", 45000);
    replay_only.playback_ = true;
    store.enrich (replay_only);
    QCOMPARE (store.size (), 0);
  }
};

QTEST_GUILESS_MAIN (TestDecodeObservations)
#include "test_decode_observations.moc"
