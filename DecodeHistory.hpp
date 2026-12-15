#ifndef DECODE_HISTORY_HPP
#define DECODE_HISTORY_HPP

#include <QDateTime>
#include <QList>
#include <QStringList>
#include <QRegularExpression>

namespace DecodeRules
{
  enum class FactSource { Unknown, Decode, OperatingContext, EntityDatabase, Logbook, User, RecentDecode, ServiceDirectory };
  struct FactProvenance final
  {
    FactSource source_ {FactSource::Unknown};
    QString source_id_ {};
    QDateTime observed_at_ {};
    int precision_ {0};
    quint64 revision_ {0};
    QString detail_ {};
  };

  struct EntityKey final
  {
    enum class Namespace { CTYPrimaryPrefix, WAEPrimaryPrefix };
    Namespace namespace_ {Namespace::CTYPrimaryPrefix};
    QString value_ {};
    bool valid () const {return value_.size () <= 256 && !value_.trimmed ().isEmpty () && (namespace_ == Namespace::CTYPrimaryPrefix || namespace_ == Namespace::WAEPrimaryPrefix);}
    QString key () const {return QString::number (static_cast<int> (namespace_)) + ':' + value_.trimmed ().toUpper ();}
  };
  inline bool operator == (EntityKey const& a, EntityKey const& b) {return a.key () == b.key ();}

  struct SubdivisionKey final
  {
    int adif_dxcc_ {0};
    QString code_ {};
    bool valid () const
    {
      static QRegularExpression const format {QStringLiteral ("\\A[A-Z0-9]+(?:-[A-Z0-9]+)*\\z")};
      return adif_dxcc_ > 0 && code_.size () <= 256 && format.match (code_.trimmed ().toUpper ()).hasMatch ();
    }
    QString key () const {return QString::number (adif_dxcc_) + ':' + code_.trimmed ().toUpper ();}
  };
  inline bool operator == (SubdivisionKey const& a, SubdivisionKey const& b) {return a.key () == b.key ();}

  struct ScopeSelector final
  {
    enum class Kind { Any, CurrentReception, Specific };
    Kind kind_ {Kind::Any};
    QString value_ {};
    QString submode_ {};
  };
  inline bool operator == (ScopeSelector const& a, ScopeSelector const& b)
  {return a.kind_ == b.kind_ && a.value_ == b.value_ && a.submode_ == b.submode_;}

  struct TimeSelector final
  {
    enum class Kind { AllTime, TodayUTC, Interval };
    Kind kind_ {Kind::AllTime};
    QDateTime since_ {};
    QDateTime until_ {};
  };
  inline bool operator == (TimeSelector const& a, TimeSelector const& b)
  {return a.kind_ == b.kind_ && a.since_ == b.since_ && a.until_ == b.until_;}

  enum class SourceCoverage { Unavailable, Partial, Complete };
  struct ConfirmationPolicy final
  {
    QString id_ {};
    QStringList accepted_authorities_ {};
  };
  inline bool operator == (ConfirmationPolicy const& a, ConfirmationPolicy const& b)
  {return a.id_ == b.id_ && a.accepted_authorities_ == b.accepted_authorities_;}
  struct ConfirmationEvidence final
  {
    enum class Status { Unconfirmed, Uploaded, Confirmed };
    QString authority_ {};
    Status status_ {Status::Unconfirmed};
    // Invalid QDate means the source supplied no confirmation date.
    QDate confirmed_on_ {};
    QString source_id_ {};
    quint64 revision_ {0};
  };
  struct ConfirmationResult final
  {
    bool policy_supported_ {false};
    SourceCoverage coverage_ {SourceCoverage::Unavailable};
    QList<ConfirmationEvidence> evidence_;
    QString source_id_ {};
    quint64 revision_ {0};
  };

  struct HistoryQuery final
  {
    enum class Dimension { Callsign, Grid, DXCC, Continent, CQZone, ITUZone, Subdivision };
    enum class Criterion { Worked, Confirmed, WorkedUnconfirmed };
    Dimension dimension_ {Dimension::Callsign};
    Criterion criterion_ {Criterion::Worked};
    // Explicit compatibility scopes; resolved selectors populate these fields.
    QString band_ {};
    QString mode_ {};
    int grid_precision_ {4};
    QDateTime since_ {};
    QDateTime until_ {};
    QString submode_ {};
    ScopeSelector band_selector_ {};
    ScopeSelector mode_selector_ {};
    TimeSelector time_ {};
    ConfirmationPolicy confirmation_policy_ {};
  };
  inline bool operator == (HistoryQuery const& a, HistoryQuery const& b)
  {
    return a.dimension_ == b.dimension_ && a.criterion_ == b.criterion_ && a.band_ == b.band_
      && a.mode_ == b.mode_ && a.submode_ == b.submode_ && a.grid_precision_ == b.grid_precision_
      && a.since_ == b.since_ && a.until_ == b.until_ && a.band_selector_ == b.band_selector_
      && a.mode_selector_ == b.mode_selector_ && a.time_ == b.time_ && a.confirmation_policy_ == b.confirmation_policy_;
  }
  struct HistoryFact final
  {
    bool known_ {false};
    bool value_ {false};
    FactProvenance provenance_ {};
    SourceCoverage coverage_ {SourceCoverage::Unavailable};
    quint64 revision_ {0};
  };

  // Positive evidence survives partial coverage; absence is meaningful only in a complete snapshot.
  inline HistoryFact confirmation_fact (ConfirmationResult const& result, ConfirmationPolicy const& policy)
  {
    HistoryFact fact;
    fact.coverage_ = result.coverage_;
    fact.revision_ = result.revision_;
    fact.provenance_ = {FactSource::Logbook, result.source_id_, {}, 0, result.revision_, {}};
    if (!result.policy_supported_ || result.coverage_ == SourceCoverage::Unavailable || policy.id_.isEmpty () || policy.accepted_authorities_.isEmpty ()) return fact;
    for (auto const& evidence : result.evidence_)
      if (evidence.status_ == ConfirmationEvidence::Status::Confirmed && policy.accepted_authorities_.contains (evidence.authority_))
        {
          fact.known_ = fact.value_ = true;
          fact.provenance_.source_id_ = evidence.source_id_;
          fact.provenance_.revision_ = evidence.revision_;
          return fact;
        }
    fact.known_ = result.coverage_ == SourceCoverage::Complete;
    return fact;
  }
}
#endif
