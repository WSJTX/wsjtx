#ifndef DECODE_RULES_HPP__
#define DECODE_RULES_HPP__

#include <QColor>
#include <QList>
#include <QMap>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>
#include <optional>
#include "DecodeHistory.hpp"


namespace DecodeRules
{
  enum class PatternMode : quint8
  {
    Simple,
    Advanced,
    Structured,
  };

  enum class SimpleMatch : quint8
  {
    Token,
    DirectionalCQ,
    // Existing orange/blue settings use sender, exchange and directional-CQ inputs.
    LegacyList,
  };

  enum class Color : quint8
  {
    None,
    Orange,
    Blue,
  };

  enum class Field : quint8
  {
    Message,
    Callsign,
    FullCallsign,
    CallsignPrefix,
    Grid,
    DXCCEntity,
    DXCCPrefix,
    Continent,
    CQZone,
    ITUZone,
    Band,
    Mode,
    RFFrequency,
    AudioFrequency,
    SNR,
    DT,
    StandardMessage,
    CountryName,
    WorkedBefore,
    WorkedToday,
    Ignored,
    PayloadWord,
    History,
    DXCCIdentity,
    Subdivision,
    ReportedGrid,
    RecentDecodedGrid,
    LoTWListed,
    LoTWUploadAge,
    CallingCQ,
    DirectedCQ,
    AddressedToMe,
    FinishingQso,
    AbsoluteDT,
    Distance,
    Bearing,
    Watchlist,
  };

  enum class Operator : quint8
  {
    EqualsAny,
    ContainsToken,
    StartsWith,
    Regex,
    Range,
    IsPresent,
    IsMissing,
    Contains,
    GridWithin,
    GridIntersects,
  };

  class SenderPattern final
  {
  public:
    SenderPattern (Operator, QString);
    Operator operation () const {return operation_;}
    QString const& value () const {return value_;}
    bool valid () const;
    bool matches (QString const& sender) const;
    bool operator == (SenderPattern const& other) const
    {return operation_ == other.operation_ && value_ == other.value_;}

  private:
    Operator operation_;
    QString value_;
    std::optional<QRegularExpression> regex_;
  };

  struct BandSlot final
  {
    QString dxcc_prefix_;
    QString band_;
    bool operator == (BandSlot const& other) const
    {return dxcc_prefix_ == other.dxcc_prefix_ && band_ == other.band_;}
  };

  struct Watchlist final
  {
    QString id_;
    QString name_;
    QList<SenderPattern> senders_;
    QList<BandSlot> slots_;
    QDateTime starts_;
    QDateTime ends_;
    bool operator == (Watchlist const& other) const
    {
      return id_ == other.id_ && name_ == other.name_ && senders_ == other.senders_
        && slots_ == other.slots_ && starts_ == other.starts_ && ends_ == other.ends_;
    }
  };

  struct SubdivisionMapping final
  {
    QString callsign_;
    SubdivisionKey subdivision_;
    QDateTime expires_;
    bool operator == (SubdivisionMapping const& other) const
    {return callsign_ == other.callsign_ && subdivision_ == other.subdivision_ && expires_ == other.expires_;}
  };

  SubdivisionKey find_subdivision (QList<SubdivisionMapping> const&, QString const&, QDateTime const&);

  enum class CallRole : quint8
  {
    Any,
    CQ,
    Target,
  };

  enum class ConditionLogic : quint8
  {
    All,
    Any,
  };

  enum class Truth { False, True, Unknown };
  struct GridRectangle final
  {
    double west_ {-180.}, south_ {-90.}, east_ {180.}, north_ {90.};
  };
  struct Condition final
  {
    Field field_ {Field::Message};
    Operator operator_ {Operator::ContainsToken};
    CallRole role_ {CallRole::Any};
    QStringList values_;
    QList<EntityKey> entities_;
    QList<SubdivisionKey> subdivisions_;
    int maximum_age_seconds_ {-1};
    double minimum_ {0.};
    double maximum_ {0.};
    bool has_minimum_ {false};
    bool has_maximum_ {false};
    bool negated_ {false};
    HistoryQuery history_ {};
    bool has_rectangle_ {false};
    GridRectangle rectangle_;
  };

  using ConditionItems = QList<Condition>;
  struct Expression final
  {
    enum class Kind { Unset, Predicate, All, Any, Not };
    Kind kind_ {Kind::Unset};
    Condition condition_;
    QList<Expression> children_;
  };


  struct CallCandidate final
  {
    QMap<Field, FactProvenance> provenance_;
    QString callsign_;
    QString full_callsign_;
    QString prefix_;
    QString grid_;
    EntityKey dxcc_identity_;
    SubdivisionKey subdivision_;
    QString recent_grid_;
    FactProvenance recent_grid_provenance_;
    QString dxcc_entity_;
    QString dxcc_prefix_;
    QString continent_;
    int cq_zone_ {0};
    int itu_zone_ {0};
    bool has_dxcc_ {false};
    bool is_cq_ {false};
    bool is_target_ {false};
    int call_start_ {-1};
    int call_length_ {0};
    int grid_start_ {-1};
    int grid_length_ {0};
  };

  struct LotWActivity final
  {
    bool available_ {false};
    bool listed_ {false};
    QDate last_upload_;
    quint64 revision_ {0};
    QDateTime snapshot_utc_;
    bool refreshing_ {false};
    QString error_;
    QString source_id_;
  };

  struct DecodeContext final
  {
    QMap<Field, FactProvenance> provenance_;
    // Providers capture one immutable snapshot and receive concrete scopes.
    // Negative answers describe loaded sources, never contacts absent from them.
    std::function<HistoryFact (CallCandidate const&, HistoryQuery const&)> history_;
    // Evidence must concern contacts matching the requested subject and scope.
    std::function<ConfirmationResult (CallCandidate const&, HistoryQuery const&)> confirmation_;
    std::function<LotWActivity (QString const&)> lotw_activity_;
    std::function<void (CallCandidate&)> geography_;
    QList<Watchlist> watchlists_;
    std::optional<bool> calling_cq_;
    std::optional<bool> addressed_to_me_;
    std::optional<bool> finishing_qso_;
    QString cq_designator_;
    QString operator_grid_;
    QString operator_call_;
    quint64 history_revision_ {0};
    quint64 confirmation_revision_ {0};
    QString observation_id_;
    QString receiver_id_;
    QString session_id_;
    QString receive_period_id_;
    QDateTime reception_utc_;
    QDateTime observation_utc_;
    QDateTime evaluation_utc_;
    bool low_confidence_ {false};
    bool playback_ {false};
    QString submode_;
    QString history_mode_;
    QString history_submode_;
    QString message_;
    // Raw deCallAndGrid values preserve compatibility without asserting grid validity.
    QString legacy_sender_;
    QString legacy_exchange_;
    QString band_;
    QString mode_;
    qint64 rf_frequency_hz_ {0};
    int audio_frequency_hz_ {0};
    double snr_ {0.};
    double dt_ {0.};
    bool has_rf_frequency_ {false};
    bool has_audio_frequency_ {false};
    bool has_snr_ {false};
    bool has_dt_ {false};
    bool has_standard_message_ {false};
    bool standard_message_ {false};
    bool has_payload_word_ {false};
    QString payload_word_;
    // Optional lazy fact resolvers. The presence of a resolver makes its field
    // available; the field is reported missing otherwise.
    std::function<bool (QString const& call, QString const& grid)> worked_before_;
    std::function<bool (QString const& call)> worked_today_;
    std::function<bool (QString const& call)> ignored_;
    std::function<QString (QString const& call)> country_name_;
    QList<CallCandidate> calls_;
  };

  using DecodeMatchContext = DecodeContext;

  bool validate_history_query (HistoryQuery const&, QString * error = nullptr);
  bool resolve_history_query (HistoryQuery const&, DecodeContext const&, HistoryQuery *);
  QString history_subject (CallCandidate const&, HistoryQuery const&);
  QString history_query_key (HistoryQuery const&);

  struct RuleDefinition
  {
    QString id_;
    QString name_;
    QString pattern_;
    PatternMode mode_ {PatternMode::Simple};
    SimpleMatch simple_match_ {SimpleMatch::Token};
    ConditionLogic condition_logic_ {ConditionLogic::All};
    bool enabled_ {true};
    bool case_sensitive_ {false};
    ConditionItems conditions_;
    Expression expression_;
  };

  using RuleDefinitions = QList<RuleDefinition>;

  struct HighlightingRule final
    : RuleDefinition
  {
    Color color_ {Color::Orange};
    bool wanted_ {true};
  };

  using HighlightingRuleItems = QList<HighlightingRule>;
  using Rule = HighlightingRule;
  using RuleItems = HighlightingRuleItems;

  enum class ActionKind : quint8
  {
    HighlightSpan,
    HighlightCall,
    Hide,
    Alert,
  };

  struct RuleAction final
  {
    ActionKind kind_ {ActionKind::HighlightSpan};
    Color color_ {Color::None};
    QColor background_;
    QColor foreground_;
    bool repeat_ {false};
    bool wanted_ {false};
  };

  using RuleActions = QList<RuleAction>;

  // A rule definition bound to one or more side effects. Matching stays in
  // RuleDefinition; consumers apply only the actions they own.
  struct BoundRule final
    : RuleDefinition
  {
    RuleActions actions_;
  };

  using BoundRules = QList<BoundRule>;
  using BoundRuleItems = BoundRules;

  struct CallHighlightMatch final
  {
    QString callsign_;
    QColor background_;
    QColor foreground_;
    bool repeat_ {false};
  };

  struct CallHighlightEvaluation final
  {
    QList<CallHighlightMatch> matches_;
    bool wanted_ {false};
  };

  struct Span final
  {
    int start_ {-1};
    int length_ {0};
  };

  struct RuleMatch final
  {
    QString rule_id_;
    int rule_index_ {-1};
    int candidate_index_ {-1};
    QList<Span> spans_;
  };

  struct Explanation final
  {
    int rule_index_ {-1};
    int candidate_index_ {-1};
    int node_index_ {-1};
    Truth outcome_ {Truth::Unknown};
    Field field_ {Field::Message};
    FactProvenance provenance_;
    Expression::Kind kind_ {Expression::Kind::Predicate};
    bool has_history_ {false};
    HistoryQuery history_ {};
    QString subject_ {};
    SourceCoverage coverage_ {SourceCoverage::Unavailable};
  };

  struct Evaluation final
  {
    QList<RuleMatch> matches_;
    QList<Explanation> explanations_;
    bool matched_ {false};
    QStringList diagnostics_;
    QList<Explanation> matched_evidence_;
    QStringList errors_;
  };

  struct EvaluationOptions final
  {
    bool include_diagnostics_ {true};
    // Evidence for these rules is retained only for matching candidates.
    QSet<int> evidence_rules_;
    // Bounds retained output and temporary per-candidate evidence during collection.
    int maximum_explanations_ {65536};
  };

  struct HighlightMatch final
  {
    int start_ {-1};
    int length_ {0};
    Color color_ {Color::None};
  };

  struct HighlightEvaluation final
  {
    QList<HighlightMatch> matches_;
    bool wanted_ {false};
  };

  class RuleSet final
  {
  public:
    RuleSet () = default;
    explicit RuleSet (RuleDefinitions const&);

    RuleDefinitions const& rules () const {return rules_;}
    Evaluation evaluate (QString const& message, bool include_diagnostics = true) const;
    Evaluation evaluate (DecodeContext const& context, bool include_diagnostics = true) const;
    Evaluation evaluate (DecodeContext const&, EvaluationOptions const&) const;
    bool valid () const {return errors_.isEmpty ();}
    QStringList errors () const {return errors_;}

  private:
    friend class PolicySet;
    struct Candidates
    {
      DecodeContext const& context;
      QMap<int, CallCandidate> geography {};
      CallCandidate const& geographic (int index);
      QString subject (int index, HistoryQuery const&);
    };
    Evaluation evaluate (Candidates&, EvaluationOptions const&) const;

    struct LegacyList final
    {
      explicit LegacyList (QString const&);
      bool matches_call (QString const&) const;
      QSet<QString> calls_, prefixes_, exclusions_, directions_;
    };

    struct CompiledRule final
    {
      RuleDefinition rule_;
      QRegularExpression expression_;
      int highlight_capture_ {-1};
      QList<QRegularExpression> condition_expressions_;
      QString error_;
      Expression root_;
      bool has_candidate_ {false};
      std::optional<LegacyList> legacy_;
    };

    RuleDefinitions rules_;
    QList<CompiledRule> compiled_rules_;
    QStringList errors_;
  };

  bool operator == (Expression const&, Expression const&);
  bool operator == (RuleDefinition const&, RuleDefinition const&);
  bool operator == (HighlightingRule const&, HighlightingRule const&);
  bool operator == (Condition const&, Condition const&);
  inline bool operator != (RuleDefinition const& lhs, RuleDefinition const& rhs) {return !(lhs == rhs);}
  inline bool operator != (HighlightingRule const& lhs, HighlightingRule const& rhs) {return !(lhs == rhs);}
  inline bool operator != (Condition const& lhs, Condition const& rhs) {return !(lhs == rhs);}

  bool validate (RuleDefinition const&, QString * error = nullptr);
  bool validate (HighlightingRule const&, QString * error = nullptr);
  RuleDefinitions definitions_for (HighlightingRuleItems const&);
  HighlightingRuleItems ensure_rule_ids (HighlightingRuleItems);
  HighlightEvaluation apply_highlighting (HighlightingRuleItems const&, Evaluation const&,
                                          bool orange_enabled = true,
                                          bool blue_enabled = true);
  BoundRule bound_rule (HighlightingRule const&);
  HighlightingRule highlighting_rule (BoundRule const&);
  RuleDefinitions definitions_for (BoundRules const&);
  HighlightEvaluation apply_span_highlights (BoundRules const&, Evaluation const&,
                                             bool orange_enabled = true,
                                             bool blue_enabled = true);
  CallHighlightEvaluation apply_call_highlights (BoundRules const&, Evaluation const&,
                                                 DecodeContext const&);
  // Case-sensitive keyword membership against the message text or its selected
  // payload word, sharing the engine's Contains/StartsWith semantics.
  bool matches_keywords (DecodeContext const&, bool use_payload_word, QStringList const& keywords);
  QColor background_color (Color);
  QColor foreground_color (Color);

  QString field_name (Field);
  QString operator_name (Operator);
  QString call_role_name (CallRole);
  QString rule_summary (RuleDefinition const&);

  bool is_call_field (Field);
  bool is_numeric_field (Field);
  bool looks_like_grid_token (QString const&);
  int message_token_start (QString const& message, QString const& token, int from = 0);
  DecodeContext context_for_message (QString const& message);

  bool matchesCallsignPrefix (QString const& configured_entries, QString const& call);
  bool matchesDirectionalCall (QString const& configured_entries,
                               QString const& directional_call);

  HighlightingRuleItems parseLegacyEntries (QString const& configured_entries,
                                            Color color,
                                            bool wanted = true);
  QString serializeLegacyEntries (HighlightingRuleItems const&, Color);

}

namespace HighlightingRules = DecodeRules;


Q_DECLARE_METATYPE (DecodeRules::HighlightingRule)
Q_DECLARE_METATYPE (DecodeRules::HighlightingRuleItems)
Q_DECLARE_METATYPE (DecodeRules::RuleSet)
Q_DECLARE_METATYPE (DecodeRules::Condition)
Q_DECLARE_METATYPE (DecodeRules::ConditionItems)

#endif
