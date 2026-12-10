#include "DecodeRules.hpp"

#include <algorithm>
#include <limits>
#include <cmath>

#include <QObject>
#include <QUuid>
#include <QStringList>
#include <QVector>
#include <QDataStream>
#include <QIODevice>

namespace
{
  QString boundary_start ()
  {
    return QStringLiteral (R"((?<![A-Z0-9/]))");
  }

  QString boundary_end ()
  {
    return QStringLiteral (R"((?![A-Z0-9/]))");
  }

  QString escaped_token (QString const& token)
  {
    return QRegularExpression::escape (token.trimmed ());
  }

  QStringList exclusions (QString const& pattern)
  {
    QStringList result;
    auto const prefix_end = pattern.indexOf (QChar {';'}, 1);
    if (prefix_end < 0) return result;

    auto tail = pattern.mid (prefix_end + 1);
    auto const next_prefix = tail.indexOf (QChar {';'});
    if (next_prefix >= 0) tail = tail.left (next_prefix);
    for (auto const& item : tail.split (QChar {'!'}, Qt::SkipEmptyParts)) result << item.toUpper ();
    return result;
  }

  QString simple_expression (HighlightingRules::RuleDefinition const& rule, int * capture, QString * error)
  {
    *capture = -1;
    auto pattern = rule.pattern_.trimmed ();
    if (pattern.isEmpty ())
      {
        if (error) *error = QObject::tr ("The pattern must not be empty.");
        return {};
      }

    if (rule.simple_match_ == HighlightingRules::SimpleMatch::DirectionalCQ)
      {
        *capture = 1;
        return boundary_start () + QStringLiteral (R"(CQ\s+()")
             + escaped_token (pattern) + QStringLiteral (")") + boundary_end ();
      }

    if (!pattern.startsWith (QChar {';'})) return boundary_start () + escaped_token (pattern) + boundary_end ();

    auto const prefix_end = pattern.indexOf (QChar {';'}, 1);
    if (prefix_end <= 1)
      {
        if (error) *error = QObject::tr ("A prefix must have a value between semicolons.");
        return {};
      }

    auto prefix = pattern.mid (1, prefix_end - 1).toUpper ();
    auto wildcard = prefix.endsWith (QChar {'*'});
    if (wildcard) prefix.chop (1);
    if (prefix.size () < 1 || prefix.size () > 3 || (wildcard && prefix.size () != 1))
      {
        if (error) *error = QObject::tr ("Prefixes are one to three characters; wildcards are only valid after one character.");
        return {};
      }

    if (!QRegularExpression {QStringLiteral (R"(^[A-Z0-9]{1,3}$)")}.match (prefix).hasMatch ())
      {
        if (error) *error = QObject::tr ("Prefixes may contain only letters and digits.");
        return {};
      }

    auto const exclusion_text = pattern.mid (prefix_end + 1);
    if (!exclusion_text.isEmpty ()
        && !QRegularExpression {QStringLiteral (R"(^!(?:[A-Z0-9]{2,3}!)+$)")}.match (exclusion_text).hasMatch ())
      {
        if (error) *error = QObject::tr ("Prefix exclusions must use !PFX! syntax and contain two or three characters.");
        return {};
      }

    auto result = boundary_start ();
    auto const excluded = exclusions (pattern);
    if (!excluded.isEmpty ())
      {
        QStringList escaped;
        for (auto const& item : excluded) escaped << QRegularExpression::escape (item);
        result += QStringLiteral ("(?!(?:") + escaped.join (QStringLiteral ("|")) + QStringLiteral (")") + QStringLiteral (")");
      }

    result += QRegularExpression::escape (prefix);
    result += prefix.size () == 1 && !wildcard
      ? QStringLiteral (R"([0-9][A-Z0-9/]*)")
      : QStringLiteral (R"([A-Z0-9/]+)");
    return result + boundary_end ();
  }

  QRegularExpression expression_for (HighlightingRules::RuleDefinition const& rule,
                                     int * capture,
                                     QString * error)
  {
    if (rule.pattern_.trimmed ().isEmpty ())
      {
        if (error) *error = QObject::tr ("The pattern must not be empty.");
        return {};
      }

    auto expression_text = rule.mode_ == HighlightingRules::PatternMode::Advanced
      ? rule.pattern_
      : simple_expression (rule, capture, error);
    if (expression_text.isEmpty ()) return {};

    QRegularExpression::PatternOptions options {QRegularExpression::UseUnicodePropertiesOption};
    if (!rule.case_sensitive_) options |= QRegularExpression::CaseInsensitiveOption;
    QRegularExpression result {expression_text, options};
    if (!result.isValid ())
      {
        if (error) *error = result.errorString ();
      }
    else
      {
        auto const empty_match = result.match (QString {});
        if (empty_match.hasMatch () && empty_match.capturedLength () == 0 && error)
          {
            *error = QObject::tr ("The pattern must match at least one character.");
          }
      }
    return result;
  }

  constexpr int maximum_decoded_message_characters {80};

  // Decoder messages are currently limited to 80 characters. The occupancy
  // grows for longer previews, while preserving first-match rule priority.
  class CharacterOccupancy final
  {
  public:
    explicit CharacterOccupancy (int character_count = maximum_decoded_message_characters)
    {
      ensure (character_count);
    }

    bool try_claim (int start, int length)
    {
      if (start < 0 || length <= 0 || start > std::numeric_limits<int>::max () - length) return false;
      auto const end = start + length;
      ensure (end);
      auto const first_word = start / bits_per_word;
      auto const last_word = (end - 1) / bits_per_word;
      auto const first_bit = start % bits_per_word;
      auto const last_bit = (end - 1) % bits_per_word;
      for (auto word = first_word; word <= last_word; ++word)
        if (words_.at (word) & mask_for_word (word, first_word, last_word, first_bit, last_bit)) return false;
      for (auto word = first_word; word <= last_word; ++word)
        words_[word] |= mask_for_word (word, first_word, last_word, first_bit, last_bit);
      return true;
    }

  private:
    static constexpr int bits_per_word {64};

    static quint64 mask_for_word (int word, int first_word, int last_word, int first_bit, int last_bit)
    {
      auto const all_bits = std::numeric_limits<quint64>::max ();
      if (first_word == last_word)
        {
          auto const first_mask = all_bits << first_bit;
          auto const last_mask = last_bit == bits_per_word - 1
            ? all_bits
            : (quint64 {1} << (last_bit + 1)) - 1;
          return first_mask & last_mask;
        }
      if (word == first_word) return all_bits << first_bit;
      if (word == last_word)
        return last_bit == bits_per_word - 1 ? all_bits : (quint64 {1} << (last_bit + 1)) - 1;
      return all_bits;
    }

    void ensure (int character_count)
    {
      if (character_count <= 0) return;
      auto const required_words = character_count / bits_per_word + (character_count % bits_per_word ? 1 : 0);
      if (required_words > words_.size ()) words_.resize (required_words);
    }

    QVector<quint64> words_;
  };

  bool field_is_text (HighlightingRules::Field field)
  {
    return !HighlightingRules::is_numeric_field (field)
      && field != HighlightingRules::Field::StandardMessage
      && field != HighlightingRules::Field::WorkedBefore
      && field != HighlightingRules::Field::WorkedToday
      && field != HighlightingRules::Field::Ignored
      && field != HighlightingRules::Field::History
      && field != HighlightingRules::Field::LoTWListed
      && field != HighlightingRules::Field::CallingCQ
      && field != HighlightingRules::Field::AddressedToMe
      && field != HighlightingRules::Field::FinishingQso;
  }

  QStringList normalized_values (HighlightingRules::Condition const& condition)
  {
    QStringList result;
    if (condition.field_ == DecodeRules::Field::DXCCIdentity)
      for (auto const& identity : condition.entities_) result << identity.key ();
    if (condition.field_ == DecodeRules::Field::Subdivision)
      for (auto const& identity : condition.subdivisions_) result << identity.key ();
    for (auto const& value : condition.values_)
      {
        auto const literal = condition.operator_ == HighlightingRules::Operator::Contains
          || condition.operator_ == HighlightingRules::Operator::StartsWith;
        auto const item = literal ? value : value.trimmed ();
        if (!item.isEmpty ()) result << item;
      }
    return result;
  }

  bool matches_literal (QString const& text, QStringList const& values, bool starts_with, Qt::CaseSensitivity sensitivity)
  {
    for (auto const& value : values)
      if (!value.isEmpty () && (starts_with ? text.startsWith (value, sensitivity) : text.contains (value, sensitivity))) return true;
    return false;
  }

  bool parse_number (QString const& text, double * result)
  {
    bool ok {false};
    auto const value = text.trimmed ().toDouble (&ok);
    ok = ok && std::isfinite (value);
    if (ok && result) *result = value;
    return ok;
  }

  bool parse_bool (QString text, bool * result)
  {
    text = text.trimmed ();
    if (text.compare (QStringLiteral ("true"), Qt::CaseInsensitive) == 0 || text == QStringLiteral ("1"))
      {
        if (result) *result = true;
        return true;
      }
    if (text.compare (QStringLiteral ("false"), Qt::CaseInsensitive) == 0 || text == QStringLiteral ("0"))
      {
        if (result) *result = false;
        return true;
      }
    return false;
  }

  QString condition_expression_text (HighlightingRules::Condition const& condition)
  {
    auto values = normalized_values (condition);
    if (values.isEmpty ()) return {};
    QStringList alternatives;
    for (auto const& value : values)
      alternatives << (condition.operator_ == HighlightingRules::Operator::Regex
                         ? QStringLiteral ("(?:") + value + QStringLiteral (")")
                         : QRegularExpression::escape (value));
    auto result = alternatives.size () == 1
      ? alternatives.first ()
      : QStringLiteral ("(?:") + alternatives.join (QStringLiteral ("|")) + QStringLiteral (")");
    if (condition.operator_ == HighlightingRules::Operator::ContainsToken
        && condition.field_ == HighlightingRules::Field::Message)
      result = boundary_start () + result + boundary_end ();
    else if (condition.operator_ == HighlightingRules::Operator::EqualsAny)
      result = QStringLiteral ("^(?:") + result + QStringLiteral (")$");
    return result;
  }

  bool locator_rectangle (QString, DecodeRules::GridRectangle *);

  bool validate_condition (HighlightingRules::Condition const& condition,
                           bool case_sensitive,
                           QString * error)
  {
    using namespace DecodeRules;
    if (static_cast<unsigned> (condition.field_) > static_cast<unsigned> (Field::Watchlist)
        || static_cast<unsigned> (condition.operator_) > static_cast<unsigned> (Operator::GridIntersects)
        || static_cast<unsigned> (condition.role_) > static_cast<unsigned> (CallRole::Target))
      {if (error) *error = QObject::tr ("Unknown predicate field, operator or role."); return false;}
    if (condition.values_.size () > 256) {if (error) *error = QObject::tr ("Too many predicate values."); return false;}
    for (auto const& value : condition.values_) if (value.size () > 4096) {if (error) *error = QObject::tr ("Predicate value is too long."); return false;}
    if ((condition.has_minimum_ && !std::isfinite (condition.minimum_)) || (condition.has_maximum_ && !std::isfinite (condition.maximum_)))
      {if (error) *error = QObject::tr ("Range bounds must be finite."); return false;}
    if (condition.field_ == Field::History && !validate_history_query (condition.history_, error)) return false;
    if (condition.field_ == Field::RecentDecodedGrid && (condition.maximum_age_seconds_ < 0 || condition.maximum_age_seconds_ > 600))
      {if (error) *error = QObject::tr ("Recent grid requires an age limit from zero to 600 seconds."); return false;}
    if ((condition.field_ == Field::Distance || condition.field_ == Field::Bearing)
        && condition.maximum_age_seconds_ != -1
        && (condition.maximum_age_seconds_ < 1 || condition.maximum_age_seconds_ > 600))
      {if (error) *error = QObject::tr ("Recent grid fallback requires an age limit from 1 to 600 seconds."); return false;}
    if (condition.field_ == Field::Watchlist && condition.operator_ != Operator::EqualsAny)
      {if (error) *error = QObject::tr ("Choose a watchlist."); return false;}
    if (condition.entities_.size () > 256 || condition.subdivisions_.size () > 256)
      {if (error) *error = QObject::tr ("Too many identity values."); return false;}
    if (condition.field_ == Field::DXCCIdentity || condition.field_ == Field::Subdivision)
      {
        bool valid = (condition.operator_ == Operator::EqualsAny || condition.operator_ == Operator::IsPresent || condition.operator_ == Operator::IsMissing);
        if (condition.field_ == Field::DXCCIdentity)
          {
            valid = valid && condition.values_.isEmpty () && condition.subdivisions_.isEmpty ();
            for (auto const& key : condition.entities_) valid = valid && key.valid () && key.namespace_ == EntityKey::Namespace::CTYPrimaryPrefix;
          }
        else
          {
            valid = valid && condition.entities_.isEmpty ();
            for (auto const& key : condition.subdivisions_) valid = valid && key.valid ();
            for (auto const& value : condition.values_)
              {
                auto const parts = value.split (':');
                auto const identity = SubdivisionKey {parts.value (0).toInt (), parts.value (1)};
                valid = valid && parts.size () == 2 && identity.valid () && value == identity.key ();
              }
          }
        if (!valid) {if (error) *error = QObject::tr ("Identity predicates require typed identities and equality or presence."); return false;}
      }
    else if (!condition.entities_.isEmpty () || !condition.subdivisions_.isEmpty ())
      {if (error) *error = QObject::tr ("Typed identities require an identity predicate."); return false;}
    if (condition.operator_ == Operator::GridWithin || condition.operator_ == Operator::GridIntersects)
      {
        bool valid = condition.field_ == Field::Grid || condition.field_ == Field::ReportedGrid || condition.field_ == Field::RecentDecodedGrid;
        if (condition.has_rectangle_)
          {
            auto const& r = condition.rectangle_;
            valid = valid && std::isfinite (r.west_) && std::isfinite (r.east_) && std::isfinite (r.south_) && std::isfinite (r.north_)
              && r.west_ >= -180 && r.west_ <= 180 && r.east_ >= -180 && r.east_ <= 180
              && r.south_ >= -90 && r.north_ <= 90 && r.south_ < r.north_ && r.west_ != r.east_;
          }
        else
          {
            valid = valid && !condition.values_.isEmpty ();
            for (auto const& value : condition.values_) {GridRectangle r; valid = locator_rectangle (value, &r) && valid;}
          }
        if (!valid && error) *error = QObject::tr ("Grid predicates require valid locator regions or a geographic rectangle.");
        return valid;
      }
    if (!HighlightingRules::is_call_field (condition.field_) && condition.role_ != HighlightingRules::CallRole::Any)
      {
        if (error) *error = QObject::tr ("Only callsign-related conditions can select a call role.");
        return false;
      }
    if (is_numeric_field (condition.field_) && (condition.operator_ == Operator::StartsWith || condition.operator_ == Operator::Contains || condition.operator_ == Operator::ContainsToken))
      {if (error) *error = QObject::tr ("Numeric facts do not support text predicates."); return false;}
    if (!field_is_text (condition.field_) && !is_numeric_field (condition.field_)
        && condition.operator_ != Operator::EqualsAny && condition.operator_ != Operator::IsPresent && condition.operator_ != Operator::IsMissing)
      {if (error) *error = QObject::tr ("Boolean facts support equality and presence predicates."); return false;}
    if (condition.operator_ == HighlightingRules::Operator::Range)
      {
        if (!HighlightingRules::is_numeric_field (condition.field_))
          {
            if (error) *error = QObject::tr ("Ranges are only valid for numeric fields.");
            return false;
          }
        if (!condition.has_minimum_ && !condition.has_maximum_)
          {
            if (error) *error = QObject::tr ("A range must have a minimum or maximum.");
            return false;
          }
        if (condition.has_minimum_ && condition.has_maximum_ && condition.minimum_ > condition.maximum_)
          {
            if (error) *error = QObject::tr ("A range minimum cannot exceed its maximum.");
            return false;
          }
        return true;
      }

    if (condition.operator_ == HighlightingRules::Operator::IsPresent
        || condition.operator_ == HighlightingRules::Operator::IsMissing)
      return true;

    auto const values = normalized_values (condition);
    if (values.isEmpty ())
      {
        if (error) *error = QObject::tr ("Every condition must have a value.");
        return false;
      }
    if (HighlightingRules::is_numeric_field (condition.field_) && condition.operator_ != HighlightingRules::Operator::Regex)
      for (auto const& value : values)
        {
          double parsed {0.};
          if (!parse_number (value, &parsed))
            {
              if (error) *error = QObject::tr ("Numeric conditions require numeric values.");
              return false;
            }
        }
    if (!field_is_text (condition.field_) && !is_numeric_field (condition.field_))
      for (auto const& value : values)
        {
          bool parsed {false};
          if (!parse_bool (value, &parsed))
            {
              if (error) *error = QObject::tr ("Boolean values must be true or false.");
              return false;
            }
        }
    if (condition.operator_ == HighlightingRules::Operator::Regex)
      {
        QRegularExpression::PatternOptions options {QRegularExpression::UseUnicodePropertiesOption};
        if (!case_sensitive) options |= QRegularExpression::CaseInsensitiveOption;
        for (auto const& value : values)
          {
            QRegularExpression expression {value, options};
            if (!expression.isValid ())
              {
                if (error) *error = expression.errorString ();
                return false;
              }
            auto const empty = expression.match (QString {});
            if (empty.hasMatch () && empty.capturedLength () == 0)
              {
                if (error) *error = QObject::tr ("A regular expression must match at least one character.");
                return false;
              }
          }
      }
    if (!field_is_text (condition.field_) && condition.operator_ == HighlightingRules::Operator::ContainsToken)
      {
        if (error) *error = QObject::tr ("Contains-token is only valid for text fields.");
        return false;
      }
    return true;
  }

  bool locator_rectangle (QString text, DecodeRules::GridRectangle * result)
  {
    text = text.toUpper ();
    if (text.size () < 2 || text.size () > 8 || text.size () % 2) return false;
    int west = 0, south = 0, extent = 43200;
    for (int pair = 0; pair < text.size () / 2; ++pair)
      {
        bool const letters = pair % 2 == 0;
        int const count = pair == 0 ? 18 : letters ? 24 : 10;
        int const x = text.at (2 * pair).unicode () - (letters ? 'A' : '0');
        int const y = text.at (2 * pair + 1).unicode () - (letters ? 'A' : '0');
        if (x < 0 || x >= count || y < 0 || y >= count) return false;
        extent /= count;
        west += x * extent; south += y * extent;
      }
    *result = {-180. + west / 120., -90. + south / 240.,
               -180. + (west + extent) / 120., -90. + (south + extent) / 240.};
    return true;
  }

  DecodeRules::Truth grid_matches (DecodeRules::Condition const& condition, QString const& grid)
  {
    using namespace DecodeRules;
    GridRectangle cell;
    if (!locator_rectangle (grid, &cell)) return Truth::Unknown;
    QList<GridRectangle> regions;
    if (condition.has_rectangle_) regions << condition.rectangle_;
    else for (auto const& value : condition.values_) {GridRectangle r; if (locator_rectangle (value, &r)) regions << r;}
    bool overlap = false;
    for (auto const& r : regions)
      {
        // A west > east rectangle crosses the date line.
        QList<GridRectangle> pieces;
        if (r.west_ > r.east_) pieces << GridRectangle {r.west_, r.south_, 180., r.north_} << GridRectangle {-180., r.south_, r.east_, r.north_};
        else pieces << r;
        for (auto const& part : pieces)
          {
            bool const intersects = cell.west_ < part.east_ && cell.east_ > part.west_ && cell.south_ < part.north_ && cell.north_ > part.south_;
            overlap = overlap || intersects;
            if (condition.operator_ == Operator::GridIntersects && intersects) return Truth::True;
            if (cell.west_ >= part.west_ && cell.east_ <= part.east_ && cell.south_ >= part.south_ && cell.north_ <= part.north_) return Truth::True;
          }
      }
    return overlap && condition.operator_ == Operator::GridWithin ? Truth::Unknown : Truth::False;
  }

  struct FieldValue final
  {
    FieldValue (bool available_value = false, bool numeric_value = false, double number_value = 0.,
                QString text_value = {}, int start_value = -1, int length_value = 0,
                DecodeRules::FactProvenance source = {})
      : available {available_value}, numeric {numeric_value}, number {number_value}, text {std::move (text_value)},
        start {start_value}, length {length_value}, provenance {std::move (source)} {}
    bool available {false};
    bool numeric {false};
    double number {0.};
    QString text;
    int start {-1};
    int length {0};
    DecodeRules::FactProvenance provenance;
    DecodeRules::SourceCoverage coverage {DecodeRules::SourceCoverage::Unavailable};
  };

  FieldValue boolean_value (std::optional<bool> value)
  {
    return {value.has_value (), false, 0., value.value_or (false) ? QStringLiteral ("true") : QStringLiteral ("false")};
  }

  FieldValue location_value (DecodeRules::DecodeContext const& context, DecodeRules::CallCandidate const& candidate,
                             DecodeRules::Condition const& condition)
  {
    using namespace DecodeRules;
    GridRectangle origin, destination;
    if (!locator_rectangle (context.operator_grid_, &origin)) return {};
    auto grid = candidate.grid_;
    auto source = candidate.provenance_.value (Field::ReportedGrid, candidate.provenance_.value (Field::Grid));
    if (source.source_ != FactSource::Decode || !locator_rectangle (grid, &destination))
      {
        grid = candidate.recent_grid_;
        source = candidate.recent_grid_provenance_;
        if (condition.maximum_age_seconds_ < 1 || context.playback_
            || source.source_ != FactSource::RecentDecode || !source.observed_at_.isValid ()
            || !context.observation_utc_.isValid () || source.observed_at_ > context.observation_utc_
            || source.observed_at_.msecsTo (context.observation_utc_) > qint64 {condition.maximum_age_seconds_} * 1000
            || !locator_rectangle (grid, &destination)) return {};
      }

    constexpr double radians_per_degree = 0.017453292519943295;
    auto const lat1 = (origin.south_ + origin.north_) * 0.5 * radians_per_degree;
    auto const lat2 = (destination.south_ + destination.north_) * 0.5 * radians_per_degree;
    auto const dlng = (destination.west_ + destination.east_ - origin.west_ - origin.east_) * 0.5 * radians_per_degree;
    auto const east = std::cos (lat2) * std::sin (dlng);
    auto const north = std::cos (lat1) * std::sin (lat2) - std::sin (lat1) * std::cos (lat2) * std::cos (dlng);
    auto const perpendicular = std::hypot (east, north);
    source.detail_ = QObject::tr ("Estimate from locator centers %1 and %2. %3")
      .arg (context.operator_grid_, grid, source.detail_).trimmed ();
    if (condition.field_ == Field::Bearing)
      {
        if (perpendicular < 1e-12) return {false, true, 0., {}, -1, 0, source};
        auto const degrees = std::atan2 (east, north) / radians_per_degree;
        return {true, true, std::fmod (degrees + 360., 360.), {}, -1, 0, source};
      }
    constexpr double mean_earth_radius_km = 6371.0088;
    auto const dot = std::sin (lat1) * std::sin (lat2) + std::cos (lat1) * std::cos (lat2) * std::cos (dlng);
    return {true, true, mean_earth_radius_km * std::atan2 (perpendicular, dot), {}, -1, 0, source};
  }

  bool uses_geography (DecodeRules::Field field, DecodeRules::HistoryQuery::Dimension dimension)
  {
    using Field = DecodeRules::Field;
    using Dimension = DecodeRules::HistoryQuery::Dimension;
    switch (field)
      {
      case Field::DXCCIdentity: case Field::DXCCEntity: case Field::DXCCPrefix:
      case Field::Continent: case Field::CQZone: case Field::ITUZone: return true;
      case Field::History:
        return dimension == Dimension::DXCC || dimension == Dimension::Continent
          || dimension == Dimension::CQZone || dimension == Dimension::ITUZone;
      default: return false;
      }
  }

  template<typename Geography>
  DecodeRules::Truth watchlist_match (DecodeRules::DecodeContext const& context, DecodeRules::CallCandidate const& sender,
                                      QStringList const& ids, Geography geography)
  {
    using DecodeRules::Truth;
    bool uncertain = false;
    for (auto const& id : ids)
      {
        auto const list = std::find_if (context.watchlists_.cbegin (), context.watchlists_.cend (),
                                        [&id] (auto const& entry) {return entry.id_ == id;});
        if (list == context.watchlists_.cend ()
            || ((list->starts_.isValid () || list->ends_.isValid ()) && !context.reception_utc_.isValid ()))
          {
            uncertain = true;
            continue;
          }
        if ((list->starts_.isValid () && context.reception_utc_ < list->starts_)
            || (list->ends_.isValid () && context.reception_utc_ >= list->ends_)) continue;
        if (!sender.full_callsign_.isEmpty ()
            && std::any_of (list->senders_.cbegin (), list->senders_.cend (),
                            [&sender] (auto const& pattern) {return pattern.matches (sender.full_callsign_);})) return Truth::True;
        if (list->slots_.isEmpty ()) continue;
        if (context.band_.isEmpty ())
          {
            uncertain = true;
            continue;
          }
        for (auto const& slot : list->slots_)
          if (slot.band_.compare (context.band_, Qt::CaseInsensitive) == 0)
            {
              auto const& identity = geography ().dxcc_identity_;
              if (!identity.valid ()) uncertain = true;
              else if (identity.namespace_ == DecodeRules::EntityKey::Namespace::CTYPrimaryPrefix
                       && identity.value_.compare (slot.dxcc_prefix_, Qt::CaseInsensitive) == 0) return Truth::True;
            }
      }
    return uncertain ? Truth::Unknown : Truth::False;
  }

  DecodeRules::HistoryFact history_value (DecodeRules::DecodeContext const& context,
                                          DecodeRules::CallCandidate const& candidate,
                                          DecodeRules::HistoryQuery query)
  {
    using namespace DecodeRules;
    using Criterion = HistoryQuery::Criterion;
    if (query.criterion_ == Criterion::Worked)
      return context.history_ ? context.history_ (candidate, query) : HistoryFact {};
    auto const unconfirmed = query.criterion_ == Criterion::WorkedUnconfirmed;
    query.criterion_ = Criterion::Confirmed;
    auto confirmed = context.confirmation_
      ? confirmation_fact (context.confirmation_ (candidate, query), query.confirmation_policy_)
      : HistoryFact {};
    if (!unconfirmed) return confirmed;
    if (confirmed.value_)
      {
        confirmed.value_ = false;
        return confirmed;
      }
    query.criterion_ = Criterion::Worked;
    auto const worked = context.history_ ? context.history_ (candidate, query) : HistoryFact {};
    if (worked.known_ && !worked.value_) return worked;
    confirmed.known_ = confirmed.known_ && worked.known_;
    confirmed.value_ = confirmed.known_;
    return confirmed;
  }

  FieldValue context_value (HighlightingRules::DecodeMatchContext const& context,
                            HighlightingRules::Field field)
  {
    using Field = HighlightingRules::Field;
    switch (field)
      {
      case Field::Message: return {true, false, 0., context.message_, 0, static_cast<int> (context.message_.size ())};
      case Field::Band: return {!context.band_.isEmpty (), false, 0., context.band_, -1, 0};
      case Field::Mode: return {!context.mode_.isEmpty (), false, 0., context.mode_, -1, 0};
      case Field::RFFrequency: return {context.has_rf_frequency_, true, static_cast<double> (context.rf_frequency_hz_), {}, -1, 0};
      case Field::AudioFrequency: return {context.has_audio_frequency_, true, static_cast<double> (context.audio_frequency_hz_), {}, -1, 0};
      case Field::SNR: return {context.has_snr_, true, context.snr_, {}, -1, 0};
      case Field::DT: return {context.has_dt_, true, context.dt_, {}, -1, 0};
      case Field::AbsoluteDT: return {context.has_dt_ && std::isfinite (context.dt_), true, std::abs (context.dt_)};
      case Field::CallingCQ: return boolean_value (context.calling_cq_);
      case Field::DirectedCQ: return {context.calling_cq_.has_value (), false, 0., context.cq_designator_};
      case Field::AddressedToMe: return boolean_value (context.addressed_to_me_);
      case Field::FinishingQso: return boolean_value (context.finishing_qso_);
      case Field::StandardMessage:
        return {context.has_standard_message_, false, 0., context.standard_message_ ? QStringLiteral ("true") : QStringLiteral ("false"), -1, 0};
      case Field::PayloadWord:
        return {context.has_payload_word_, false, 0., context.payload_word_, -1, 0};
      default: break;
      }
    return {};
  }

  FieldValue candidate_value (HighlightingRules::DecodeMatchContext const& context,
                              HighlightingRules::CallCandidate const& candidate,
                              HighlightingRules::Field field)
  {
    using Field = HighlightingRules::Field;
    switch (field)
      {
      case Field::Callsign: return {!candidate.callsign_.isEmpty (), false, 0., candidate.callsign_, candidate.call_start_, candidate.call_length_};
      case Field::FullCallsign: return {!candidate.full_callsign_.isEmpty (), false, 0., candidate.full_callsign_, candidate.call_start_, candidate.call_length_};
      case Field::CallsignPrefix: return {!candidate.prefix_.isEmpty (), false, 0., candidate.prefix_, candidate.call_start_, candidate.call_length_};
      case Field::ReportedGrid: return {!candidate.grid_.isEmpty () && candidate.provenance_.value (Field::Grid).source_ == DecodeRules::FactSource::Decode, false, 0., candidate.grid_, candidate.grid_start_, candidate.grid_length_};
      case Field::Grid: return {!candidate.grid_.isEmpty (), false, 0., candidate.grid_, candidate.grid_start_, candidate.grid_length_};
      case Field::DXCCIdentity: return {candidate.dxcc_identity_.valid () && candidate.dxcc_identity_.namespace_ == DecodeRules::EntityKey::Namespace::CTYPrimaryPrefix, false, 0., candidate.dxcc_identity_.key (), candidate.call_start_, candidate.call_length_};
      case Field::Subdivision: return {candidate.subdivision_.valid (), false, 0., candidate.subdivision_.key (), candidate.call_start_, candidate.call_length_};
      case Field::DXCCEntity: return {candidate.has_dxcc_ && !candidate.dxcc_entity_.isEmpty (), false, 0., candidate.dxcc_entity_, candidate.call_start_, candidate.call_length_};
      case Field::DXCCPrefix: return {candidate.has_dxcc_ && !candidate.dxcc_prefix_.isEmpty (), false, 0., candidate.dxcc_prefix_, candidate.call_start_, candidate.call_length_};
      case Field::Continent: return {!candidate.continent_.isEmpty (), false, 0., candidate.continent_, candidate.call_start_, candidate.call_length_};
      case Field::CQZone: return {candidate.cq_zone_ > 0, true, static_cast<double> (candidate.cq_zone_), {}, candidate.call_start_, candidate.call_length_};
      case Field::ITUZone: return {candidate.itu_zone_ > 0, true, static_cast<double> (candidate.itu_zone_), {}, candidate.call_start_, candidate.call_length_};
      case Field::LoTWListed:
      case Field::LoTWUploadAge:
        {
          if (!context.lotw_activity_) break;
          auto const activity = context.lotw_activity_ (candidate.full_callsign_);
          auto source = DecodeRules::FactProvenance {DecodeRules::FactSource::ServiceDirectory, activity.source_id_, activity.snapshot_utc_, 0, activity.revision_, activity.error_};
          if (!activity.available_) return {false, false, 0., {}, -1, 0, source};
          if (field == Field::LoTWListed)
            {
              source.detail_ = activity.listed_ ? QStringLiteral ("Listed in this directory snapshot") : QStringLiteral ("Not listed in this directory snapshot");
              return {true, false, 0., activity.listed_ ? QStringLiteral ("true") : QStringLiteral ("false"), candidate.call_start_, candidate.call_length_, source};
            }
          if (!activity.listed_ || !activity.last_upload_.isValid () || !context.evaluation_utc_.isValid ()) return {false, true, 0., {}, -1, 0, source};
          auto const age = activity.last_upload_.daysTo (context.evaluation_utc_.toUTC ().date ());
          return {age >= 0, true, static_cast<double> (age), {}, candidate.call_start_, candidate.call_length_, source};
        }
      case Field::CountryName:
        {
          if (!context.country_name_) break;
          auto const name = context.country_name_ (candidate.full_callsign_);
          if (name.isEmpty ()) break;
          return {true, false, 0., name, candidate.call_start_, candidate.call_length_};
        }
      case Field::WorkedBefore:
        {
          if (!context.worked_before_) break;
          auto const worked = context.worked_before_ (candidate.full_callsign_, candidate.grid_);
          return {true, false, 0., worked ? QStringLiteral ("true") : QStringLiteral ("false"), candidate.call_start_, candidate.call_length_};
        }
      case Field::WorkedToday:
        {
          if (!context.worked_today_) break;
          auto const worked = context.worked_today_ (candidate.full_callsign_);
          return {true, false, 0., worked ? QStringLiteral ("true") : QStringLiteral ("false"), candidate.call_start_, candidate.call_length_};
        }
      case Field::Ignored:
        {
          if (!context.ignored_) break;
          auto const ignored = context.ignored_ (candidate.full_callsign_);
          return {true, false, 0., ignored ? QStringLiteral ("true") : QStringLiteral ("false"), candidate.call_start_, candidate.call_length_};
        }
      default: break;
      }
    return {};
  }

  bool role_matches (HighlightingRules::CallCandidate const& candidate,
                     HighlightingRules::CallRole role)
  {
    return role == HighlightingRules::CallRole::Any
      || (role == HighlightingRules::CallRole::CQ && candidate.is_cq_)
      || (role == HighlightingRules::CallRole::Target && candidate.is_target_);
  }

  bool compare_text (QString const& lhs, QString const& rhs, bool case_sensitive)
  {
    return case_sensitive ? lhs == rhs : lhs.compare (rhs, Qt::CaseInsensitive) == 0;
  }

  bool condition_matches (HighlightingRules::Condition const& condition,
                          FieldValue const& value,
                          QRegularExpression const& expression,
                          bool case_sensitive)
  {
    if (condition.operator_ == HighlightingRules::Operator::IsPresent
        || condition.operator_ == HighlightingRules::Operator::IsMissing)
      {
        bool const present = value.available && (condition.field_ != DecodeRules::Field::DirectedCQ || !value.text.isEmpty ());
        bool const matched = present == (condition.operator_ == HighlightingRules::Operator::IsPresent);
        return condition.negated_ ? !matched : matched;
      }
    if (!value.available) return false;
    bool matched {false};
    auto const values = normalized_values (condition);
    switch (condition.operator_)
      {
      case HighlightingRules::Operator::EqualsAny:
        if (value.numeric)
          for (auto const& item : values)
            {
              double wanted {0.};
              if (parse_number (item, &wanted) && qFuzzyCompare (value.number + 1., wanted + 1.)) matched = true;
            }
        else
          for (auto const& item : values)
            {
              bool wanted_bool {false};
              if (!field_is_text (condition.field_) && !value.numeric && parse_bool (item, &wanted_bool))
                matched = matched || (wanted_bool == (value.text == QStringLiteral ("true")));
              else matched = matched || compare_text (value.text, item, case_sensitive);
            }
        break;
      case HighlightingRules::Operator::ContainsToken:
        if (condition.field_ == HighlightingRules::Field::Message) matched = expression.match (value.text).hasMatch ();
        else for (auto const& item : values) matched = matched || value.text.contains (item, case_sensitive ? Qt::CaseSensitive : Qt::CaseInsensitive);
        break;
      case HighlightingRules::Operator::StartsWith:
        matched = matches_literal (value.text, values, true, case_sensitive ? Qt::CaseSensitive : Qt::CaseInsensitive);
        break;
      case HighlightingRules::Operator::Contains:
        matched = matches_literal (value.text, values, false, case_sensitive ? Qt::CaseSensitive : Qt::CaseInsensitive);
        break;
      case HighlightingRules::Operator::Regex:
        matched = expression.match (value.numeric ? QString::number (value.number) : value.text).hasMatch ();
        break;
      case HighlightingRules::Operator::Range:
        if (value.numeric) matched = (!condition.has_minimum_ || value.number >= condition.minimum_)
          && (!condition.has_maximum_ || value.number <= condition.maximum_);
        break;
      case HighlightingRules::Operator::GridWithin:
      case HighlightingRules::Operator::GridIntersects:
        break;
      case HighlightingRules::Operator::IsPresent:
      case HighlightingRules::Operator::IsMissing:
        matched = true;
        break;
      }
    return condition.negated_ ? !matched : matched;
  }

  QString rule_name (HighlightingRules::RuleDefinition const& rule)
  {
    return rule.name_.isEmpty () ? QObject::tr ("Unnamed rule") : rule.name_;
  }

  QString match_rule_id (HighlightingRules::RuleDefinition const& rule, int index)
  {
    return rule.id_.isEmpty () ? QStringLiteral ("rule-%1").arg (index + 1) : rule.id_;
  }

  void append_span (QList<HighlightingRules::Span> * spans, CharacterOccupancy * occupancy, int start, int length)
  {
    if (spans && occupancy && occupancy->try_claim (start, length)) spans->append (HighlightingRules::Span {start, length});
  }

  void append_condition_matches (QList<HighlightingRules::Span> * spans,
                                 CharacterOccupancy * occupancy,
                                 HighlightingRules::Condition const& condition,
                                 FieldValue const& value,
                                 QRegularExpression const& expression)
  {
    if (condition.negated_ || !value.available) return;
    if (condition.field_ == HighlightingRules::Field::Message)
      {
        if (condition.operator_ == HighlightingRules::Operator::ContainsToken || condition.operator_ == HighlightingRules::Operator::Regex)
          {
            auto iterator = expression.globalMatch (value.text);
            while (iterator.hasNext ())
              {
                auto const match = iterator.next ();
                append_span (spans, occupancy, match.capturedStart (), match.capturedLength ());
              }
          }
        else if (condition.operator_ == HighlightingRules::Operator::EqualsAny)
          append_span (spans, occupancy, value.start, value.length);
      }
    else append_span (spans, occupancy, value.start, value.length);
  }

}

namespace DecodeRules
{
  SenderPattern::SenderPattern (Operator operation, QString value)
    : operation_ {operation}, value_ {std::move (value)}
  {
    if (operation_ == Operator::Regex && !value_.isEmpty () && value_.size () <= 4096)
      regex_.emplace (value_, QRegularExpression::CaseInsensitiveOption);
  }

  bool SenderPattern::valid () const
  {
    if (operation_ == Operator::Regex) return regex_ && regex_->isValid ();
    static QRegularExpression const call_pattern {QStringLiteral (R"(\A[A-Z0-9/]+\z)"), QRegularExpression::CaseInsensitiveOption};
    return (operation_ == Operator::EqualsAny || operation_ == Operator::StartsWith || operation_ == Operator::Contains)
      && value_.size () <= 4096 && call_pattern.match (value_).hasMatch ();
  }

  bool SenderPattern::matches (QString const& sender) const
  {
    switch (operation_)
      {
      case Operator::EqualsAny: return sender.compare (value_, Qt::CaseInsensitive) == 0;
      case Operator::StartsWith: return sender.startsWith (value_, Qt::CaseInsensitive);
      case Operator::Contains: return sender.contains (value_, Qt::CaseInsensitive);
      case Operator::Regex: return regex_ && regex_->match (sender).hasMatch ();
      default: return false;
      }
  }

  RuleSet::LegacyList::LegacyList (QString const& entries)
  {
    // Commas terminate exact calls and semicolons terminate prefixes.
    static QRegularExpression const token_re {QStringLiteral (R"((?:\A|(?<=[,;]))([^,;]+)(?=([,;])))")};
    auto tokens = token_re.globalMatch (entries);
    while (tokens.hasNext ())
      {
        auto const token = tokens.next ();
        if (token.captured (2) == ",") calls_.insert (token.captured (1));
        else prefixes_.insert (token.captured (1));
      }
    static QRegularExpression const exclusion_re {QStringLiteral (R"(!([^!]{2,3})(?=!))")};
    auto exclusions = exclusion_re.globalMatch (entries);
    while (exclusions.hasNext ()) exclusions_.insert (exclusions.next ().captured (1));
    for (auto const& entry : entries.split (','))
      if (!entry.trimmed ().isEmpty ()) directions_.insert (entry.trimmed ().toUpper ());
  }

  bool RuleSet::LegacyList::matches_call (QString const& call) const
  {
    return call.size () >= 3 && !exclusions_.contains (call.left (2)) && !exclusions_.contains (call.left (3))
      && (calls_.contains (call) || prefixes_.contains (call.left (3)) || prefixes_.contains (call.left (2))
          || (prefixes_.contains (call.left (1)) && call.at (1).isDigit ())
          || prefixes_.contains (call.left (1) + '*'));
  }

  SubdivisionKey find_subdivision (QList<SubdivisionMapping> const& mappings, QString const& call, QDateTime const& utc)
  {
    if (!utc.isValid () || call.isEmpty ()) return {};
    SubdivisionKey found;
    for (auto const& mapping : mappings)
      if (mapping.callsign_.compare (call, Qt::CaseInsensitive) == 0
          && mapping.expires_.isValid () && utc < mapping.expires_ && mapping.subdivision_.valid ())
        {
          if (found.valid () && !(found == mapping.subdivision_)) return {};
          found = mapping.subdivision_;
        }
    return found;
  }

  bool validate_history_query (HistoryQuery const& query, QString * error)
  {
    auto fail = [&] () {if (error) *error = QObject::tr ("Invalid or conflicting history scope."); return false;};
    if (static_cast<unsigned> (query.dimension_) > static_cast<unsigned> (HistoryQuery::Dimension::Subdivision)
        || static_cast<unsigned> (query.criterion_) > static_cast<unsigned> (HistoryQuery::Criterion::WorkedUnconfirmed)
        || (query.grid_precision_ != 2 && query.grid_precision_ != 4 && query.grid_precision_ != 6 && query.grid_precision_ != 8)) return fail ();
    auto valid_selector = [] (ScopeSelector const& selector, bool mode) {
      if (static_cast<unsigned> (selector.kind_) > static_cast<unsigned> (ScopeSelector::Kind::Specific)) return false;
      if (selector.kind_ == ScopeSelector::Kind::Specific) return !selector.value_.trimmed ().isEmpty () && selector.value_.size () <= 256 && selector.submode_.size () <= 256 && selector.value_.trimmed () != "*" && selector.submode_.trimmed () != "*" && (mode || selector.submode_.isEmpty ());
      return selector.value_.isEmpty () && selector.submode_.isEmpty ();
    };
    if (!valid_selector (query.band_selector_, false) || !valid_selector (query.mode_selector_, true)
        || (query.mode_.isEmpty () && !query.submode_.isEmpty ())) return fail ();
    if (query.band_.trimmed () == "*" || query.mode_.trimmed () == "*" || query.submode_.trimmed () == "*"
        || query.band_.size () > 256 || query.mode_.size () > 256 || query.submode_.size () > 256
        || (query.band_selector_.kind_ != ScopeSelector::Kind::Any && !query.band_.isEmpty ())
        || (query.mode_selector_.kind_ != ScopeSelector::Kind::Any && (!query.mode_.isEmpty () || !query.submode_.isEmpty ()))
        || (query.time_.kind_ != TimeSelector::Kind::AllTime && (query.since_.isValid () || query.until_.isValid ()))) return fail ();
    auto const& time = query.time_;
    if (static_cast<unsigned> (time.kind_) > static_cast<unsigned> (TimeSelector::Kind::Interval)) return fail ();
    if (time.kind_ == TimeSelector::Kind::Interval)
      {
        if (!time.since_.isValid () || !time.until_.isValid () || time.since_ >= time.until_) return fail ();
      }
    else if (time.since_.isValid () || time.until_.isValid ()) return fail ();
    if (query.since_.isValid () && query.until_.isValid () && query.since_ >= query.until_) return fail ();
    if (query.confirmation_policy_.id_.size () > 256 || query.confirmation_policy_.accepted_authorities_.size () > 256) return fail ();
    for (auto const& authority : query.confirmation_policy_.accepted_authorities_)
      if (authority.trimmed ().isEmpty () || authority.size () > 256) return fail ();
    return true;
  }

  bool resolve_history_query (HistoryQuery const& query, DecodeContext const& context, HistoryQuery * output)
  {
    *output = query;
    if (!validate_history_query (query)) return false;
    auto resolve = [] (ScopeSelector const& selector, QString const& current, QString * value) {
      switch (selector.kind_)
        {
        case ScopeSelector::Kind::Any: return true;
        case ScopeSelector::Kind::CurrentReception: *value = current; return !current.isEmpty ();
        case ScopeSelector::Kind::Specific: *value = selector.value_; return true;
        }
      return false;
    };
    if (!resolve (query.band_selector_, context.band_, &output->band_)
        || !resolve (query.mode_selector_, context.history_mode_.isEmpty () ? context.mode_ : context.history_mode_, &output->mode_)) return false;
    if (query.mode_selector_.kind_ == ScopeSelector::Kind::CurrentReception) output->submode_ = context.history_mode_.isEmpty () ? context.submode_ : context.history_submode_;
    if (query.mode_selector_.kind_ == ScopeSelector::Kind::Specific) output->submode_ = query.mode_selector_.submode_;
    if (query.time_.kind_ == TimeSelector::Kind::TodayUTC)
      {
        if (!context.evaluation_utc_.isValid ()) return false;
        output->since_ = QDateTime {context.evaluation_utc_.toUTC ().date (), QTime {0, 0}, Qt::UTC};
        output->until_ = output->since_.addDays (1);
      }
    else if (query.time_.kind_ == TimeSelector::Kind::Interval)
      {
        output->since_ = query.time_.since_.toUTC ();
        output->until_ = query.time_.until_.toUTC ();
      }
    else
      {
        if (output->since_.isValid ()) output->since_ = output->since_.toUTC ();
        if (output->until_.isValid ()) output->until_ = output->until_.toUTC ();
      }
    output->band_selector_ = {};
    output->mode_selector_ = {};
    output->time_ = {};
    return validate_history_query (*output);
  }

  QString history_subject (CallCandidate const& candidate, HistoryQuery const& query)
  {
    switch (query.dimension_)
      {
      case HistoryQuery::Dimension::Callsign: return (candidate.full_callsign_.isEmpty () ? candidate.callsign_ : candidate.full_callsign_).trimmed ().toUpper ();
      case HistoryQuery::Dimension::Grid:
        {
          GridRectangle rectangle;
          return candidate.grid_.size () >= query.grid_precision_ && locator_rectangle (candidate.grid_, &rectangle)
            ? candidate.grid_.left (query.grid_precision_).toUpper () : QString {};
        }
      case HistoryQuery::Dimension::DXCC: return candidate.dxcc_identity_.valid () ? candidate.dxcc_identity_.key () : QString {};
      case HistoryQuery::Dimension::Continent: return candidate.continent_.toUpper ();
      case HistoryQuery::Dimension::CQZone: return candidate.cq_zone_ > 0 ? QString::number (candidate.cq_zone_) : QString {};
      case HistoryQuery::Dimension::ITUZone: return candidate.itu_zone_ > 0 ? QString::number (candidate.itu_zone_) : QString {};
      case HistoryQuery::Dimension::Subdivision: return candidate.subdivision_.valid () ? candidate.subdivision_.key () : QString {};
      }
    return {};
  }

  QString history_query_key (HistoryQuery const& query)
  {
    QByteArray bytes;
    QDataStream stream {&bytes, QIODevice::WriteOnly};
    stream << qint32 (query.dimension_) << qint32 (query.criterion_) << query.band_ << query.mode_ << query.submode_
      << qint32 (query.grid_precision_) << query.since_ << query.until_ << query.confirmation_policy_.id_ << query.confirmation_policy_.accepted_authorities_;
    return QString::fromLatin1 (bytes.toBase64 ());
  }

  RuleSet::RuleSet (RuleDefinitions const& rules)
    : rules_ {rules}
  {
    if (rules.size () > 1024) {errors_ << QObject::tr ("Too many rules."); return;}
    for (auto const& rule : rules_)
      {
        CompiledRule compiled;
        compiled.rule_ = rule;
        compiled.root_ = rule.expression_;
        if (static_cast<unsigned> (rule.mode_) > static_cast<unsigned> (PatternMode::Structured)
            || static_cast<unsigned> (rule.simple_match_) > static_cast<unsigned> (SimpleMatch::LegacyList))
          compiled.error_ = QObject::tr ("Invalid pattern mode or simple matching kind.");
        if (rule.mode_ == PatternMode::Structured && rule.conditions_.isEmpty () && rule.expression_.kind_ == Expression::Kind::Unset)
          compiled.error_ = QObject::tr ("A structured rule requires an expression or conditions.");
        if (static_cast<unsigned> (rule.condition_logic_) > static_cast<unsigned> (ConditionLogic::Any))
          compiled.error_ = QObject::tr ("Invalid legacy condition logic.");
        if (compiled.root_.kind_ != Expression::Kind::Unset && !rule.conditions_.isEmpty ())
          compiled.error_ = QObject::tr ("A rule cannot have both an expression and legacy conditions.");
        if (compiled.root_.kind_ == Expression::Kind::Unset && !rule.conditions_.isEmpty ())
          {
            compiled.root_.kind_ = rule.condition_logic_ == ConditionLogic::Any ? Expression::Kind::Any : Expression::Kind::All;
            for (auto const& condition : rule.conditions_)
              {Expression leaf; leaf.kind_ = Expression::Kind::Predicate; leaf.condition_ = condition; compiled.root_.children_ << leaf;}
          }
        int nodes = 0;
        std::function<void (Expression const&, int)> compile = [&] (Expression const& node, int depth) {
          if (!compiled.error_.isEmpty ()) return;
          if (++nodes > 512 || depth > 32) {compiled.error_ = QObject::tr ("Rule expression exceeds its size or depth limit."); return;}
          if (node.kind_ == Expression::Kind::Predicate)
            {
              if (!node.children_.isEmpty ()) {compiled.error_ = QObject::tr ("A predicate cannot contain children."); return;}
              validate_condition (node.condition_, rule.case_sensitive_, &compiled.error_);
              compiled.has_candidate_ = compiled.has_candidate_ || is_call_field (node.condition_.field_);
              QRegularExpression::PatternOptions options {QRegularExpression::UseUnicodePropertiesOption};
              if (!rule.case_sensitive_) options |= QRegularExpression::CaseInsensitiveOption;
              QRegularExpression expression;
              if (node.condition_.operator_ == Operator::Regex || node.condition_.operator_ == Operator::ContainsToken)
                {
                  expression = QRegularExpression {condition_expression_text (node.condition_), options};
                  if (!expression.isValid ()) compiled.error_ = expression.errorString ();
                }
              compiled.condition_expressions_ << expression;
            }
          else if (node.kind_ == Expression::Kind::All || node.kind_ == Expression::Kind::Any || node.kind_ == Expression::Kind::Not)
            {
              if (node.children_.isEmpty () || (node.kind_ == Expression::Kind::Not && node.children_.size () != 1))
                {compiled.error_ = QObject::tr ("Boolean groups require children; NOT requires exactly one."); return;}
              for (auto const& child : node.children_) compile (child, depth + 1);
            }
          else compiled.error_ = QObject::tr ("Invalid expression node.");
        };
        if (rule.simple_match_ == SimpleMatch::LegacyList)
          {
            if (rule.mode_ != PatternMode::Simple || compiled.root_.kind_ != Expression::Kind::Unset)
              compiled.error_ = QObject::tr ("A legacy list cannot contain structured conditions.");
            else compiled.legacy_.emplace (rule.pattern_);
          }
        else if (compiled.root_.kind_ != Expression::Kind::Unset) compile (compiled.root_, 1);
        else if (rule.pattern_.size () > 4096) compiled.error_ = QObject::tr ("Rule pattern is too long.");
        else compiled.expression_ = expression_for (rule, &compiled.highlight_capture_, &compiled.error_);
        if (!compiled.error_.isEmpty ()) errors_ << rule_name (rule) + QStringLiteral (": ") + compiled.error_;
        compiled_rules_ << compiled;
      }
  }

  Evaluation RuleSet::evaluate (QString const& message, bool include_diagnostics) const
  {
    return evaluate (context_for_message (message), include_diagnostics);
  }

  Evaluation RuleSet::evaluate (DecodeContext const& context, bool include_diagnostics) const
  {
    EvaluationOptions options;
    options.include_diagnostics_ = include_diagnostics;
    return evaluate (context, options);
  }

  CallCandidate const& RuleSet::Candidates::geographic (int index)
  {
    auto const& candidate = context.calls_.at (index);
    if (!context.geography_ || candidate.dxcc_identity_.valid ()) return candidate;
    auto const found = geography.constFind (index);
    if (found != geography.cend ()) return found.value ();
    auto enriched = candidate;
    context.geography_ (enriched);
    return geography.insert (index, enriched).value ();
  }

  QString RuleSet::Candidates::subject (int index, HistoryQuery const& query)
  {
    auto const& candidate = uses_geography (Field::History, query.dimension_) ? geographic (index) : context.calls_.at (index);
    return history_subject (candidate, query);
  }

  Evaluation RuleSet::evaluate (DecodeContext const& context, EvaluationOptions const& options) const
  {
    Candidates candidates {context};
    return evaluate (candidates, options);
  }

  Evaluation RuleSet::evaluate (Candidates& candidates, EvaluationOptions const& options) const
  {
    auto const& context = candidates.context;
    Evaluation result;
    if (!valid ()) return result;
    auto const include_diagnostics = options.include_diagnostics_;
    auto fail_evidence_limit = [&] {
      result = {};
      result.errors_ << QStringLiteral ("Evaluation explanation count exceeds its limit.");
    };
    if (options.maximum_explanations_ < 0)
      {fail_evidence_limit (); return result;}
    QMap<QString, FieldValue> facts;
    for (int rule_index = 0; rule_index < compiled_rules_.size (); ++rule_index)
      {
        auto const& compiled = compiled_rules_.at (rule_index);
        if (!compiled.rule_.enabled_) continue;
        if (compiled.root_.kind_ == Expression::Kind::Unset)
          {
            RuleMatch match; match.rule_index_ = rule_index; match.rule_id_ = match_rule_id (compiled.rule_, rule_index);
            CharacterOccupancy occupancy;
            if (compiled.legacy_)
              {
                auto const& legacy = *compiled.legacy_;
                auto add = [&] (QString const& text, int start) {
                  if (start >= 0) append_span (&match.spans_, &occupancy, start, text.size ());
                };
                auto const target = std::find_if (context.calls_.cbegin (), context.calls_.cend (), [&] (CallCandidate const& call) {
                  return call.is_target_ && call.call_start_ >= 0 && call.call_length_ == context.legacy_sender_.size ()
                    && call.call_start_ <= context.message_.size () - call.call_length_
                    && QStringView {context.message_}.mid (call.call_start_, call.call_length_) == context.legacy_sender_;
                });
                auto const sender_start = target != context.calls_.cend () ? target->call_start_
                  : message_token_start (context.message_, context.legacy_sender_);
                if (legacy.matches_call (context.legacy_sender_)) add (context.legacy_sender_, sender_start);
                if (context.legacy_exchange_.size () > 3 && compiled.rule_.pattern_.contains (context.legacy_exchange_))
                  add (context.legacy_exchange_, message_token_start (context.message_, context.legacy_exchange_,
                    sender_start < 0 ? 0 : sender_start + context.legacy_sender_.size ()));
                static QRegularExpression const cq_re {QStringLiteral (R"(\ACQ +([^ ]+) +[^ ])")};
                auto const cq = cq_re.match (context.message_);
                if (cq.hasMatch () && legacy.directions_.contains (cq.captured (1).toUpper ()))
                  add (cq.captured (1), cq.capturedStart (1));
                if (!match.spans_.isEmpty ()) {result.matches_ << match; result.matched_ = true;}
                if (include_diagnostics)
                  {
                    if (result.diagnostics_.size () >= options.maximum_explanations_) {fail_evidence_limit (); return result;}
                    result.diagnostics_ << rule_name (compiled.rule_) + (match.spans_.isEmpty () ? QObject::tr (": no match") : QObject::tr (": matched"));
                  }
                continue;
              }
            auto iterator = compiled.expression_.globalMatch (context.message_);
            bool matched = false;
            while (iterator.hasNext ())
              {
                auto const found = iterator.next (); matched = true;
                int const capture = compiled.highlight_capture_ < 0 ? 0 : compiled.highlight_capture_;
                append_span (&match.spans_, &occupancy, found.capturedStart (capture), found.capturedLength (capture));
              }
            if (matched) {result.matches_ << match; result.matched_ = true;}
            if (include_diagnostics)
              {
                if (result.diagnostics_.size () >= options.maximum_explanations_) {fail_evidence_limit (); return result;}
                result.diagnostics_ << rule_name (compiled.rule_) + (matched ? QObject::tr (": matched") : QObject::tr (": no match"));
              }
            continue;
          }
        int const count = compiled.has_candidate_ ? std::max (1, static_cast<int> (context.calls_.size ())) : 1;
        for (int index = 0; index < count; ++index)
          {
            int const candidate_index = compiled.has_candidate_ && !context.calls_.isEmpty () ? index : -1;
            auto const candidate = candidate_index < 0 ? nullptr : &context.calls_.at (candidate_index);
            auto geographic_candidate = [&] () -> CallCandidate const& {
              return candidates.geographic (candidate_index);
            };
            int leaf_index = 0, node_index = 0;
            bool const retain_matched_evidence = options.evidence_rules_.contains (rule_index);
            QList<Explanation> candidate_evidence;
            bool evidence_overflow = false;
            auto const remaining_evidence = options.maximum_explanations_ - result.explanations_.size () - result.matched_evidence_.size ();
            struct NodeResult {Truth truth {Truth::Unknown}; QList<Span> spans;};
            std::function<NodeResult (Expression const&)> evaluate_node = [&] (Expression const& node) -> NodeResult {
              int const node_id = node_index++;
              NodeResult output;
              FactProvenance provenance;
              HistoryQuery explanation_history;
              QString explanation_subject;
              SourceCoverage coverage {SourceCoverage::Unavailable};
              auto const& condition = node.condition_;
              bool const predicate = node.kind_ == Expression::Kind::Predicate;
              bool const call_field = predicate && is_call_field (condition.field_);
              auto const * field_candidate = candidate && predicate && uses_geography (condition.field_, condition.history_.dimension_)
                ? &geographic_candidate () : candidate;
              bool history_available = true;
              if (predicate && condition.field_ == Field::History)
                {
                  history_available = resolve_history_query (condition.history_, context, &explanation_history);
                  if (field_candidate) explanation_subject = history_subject (*field_candidate, explanation_history);
                }
              if (call_field && condition.role_ != CallRole::Any
                  && (!candidate || !role_matches (*candidate, condition.role_)))
                {
                  ++leaf_index;
                  output.truth = Truth::False;
                }
              else if (predicate)
                {
                  auto const& regex = compiled.condition_expressions_.at (leaf_index++);
                  auto key = QString::number (call_field ? candidate_index : -1) + ':' + QString::number (static_cast<int> (condition.field_));
                  auto const& resolved = explanation_history;
                  if (condition.field_ == Field::History)
                    {
                      key += ':' + QString::number (history_available) + ':' + history_query_key (resolved) + ':' + explanation_subject
                        + ':' + QString::number (resolved.criterion_ == HistoryQuery::Criterion::Worked ? context.history_revision_ : context.confirmation_revision_);
                    }
                  if (condition.field_ == Field::RecentDecodedGrid || condition.field_ == Field::Distance || condition.field_ == Field::Bearing)
                    key += ':' + QString::number (condition.maximum_age_seconds_);
                  if (condition.field_ == Field::Watchlist) key += ':' + condition.values_.join (QChar {0x1f});
                  if (!facts.contains (key))
                    {
                      FieldValue value;
                      if (condition.field_ == Field::History)
                        {
                          if (candidate && history_available && !explanation_subject.isEmpty ())
                            {
                              auto const fact = history_value (context, *field_candidate, resolved);
                              value = {fact.known_, false, 0., fact.value_ ? QStringLiteral ("true") : QStringLiteral ("false"), candidate->call_start_, candidate->call_length_, fact.provenance_};
                              value.coverage = fact.coverage_;
                            }
                        }
                      else if (condition.field_ == Field::RecentDecodedGrid && candidate)
                        {
                          auto const current = !candidate->grid_.isEmpty () && candidate->provenance_.value (Field::Grid).source_ == FactSource::Decode;
                          auto const qualified_current = !current || (context.has_standard_message_ && context.standard_message_ && !context.low_confidence_);
                          auto const source = current ? FactProvenance {FactSource::Decode, context.observation_id_, context.observation_utc_, static_cast<int> (candidate->grid_.size ()), 0, {}} : candidate->recent_grid_provenance_;
                          auto const age = source.observed_at_.msecsTo (context.evaluation_utc_);
                          bool const identified = !context.observation_id_.trimmed ().isEmpty () && !context.receiver_id_.trimmed ().isEmpty () && !context.session_id_.trimmed ().isEmpty () && !context.receive_period_id_.trimmed ().isEmpty ();
                          bool const available = identified && qualified_current && !context.playback_ && context.evaluation_utc_.isValid () && context.reception_utc_.isValid ()
                            && context.observation_utc_.isValid () && context.reception_utc_ <= context.observation_utc_
                            && context.observation_utc_ <= context.evaluation_utc_ && context.observation_utc_.msecsTo (context.evaluation_utc_) <= 600000
                            && source.observed_at_.isValid ()
                            && source.observed_at_ <= context.observation_utc_
                            && (current || source.source_ == FactSource::RecentDecode) && age >= 0 && age <= qint64 (condition.maximum_age_seconds_) * 1000;
                          value = {available, false, 0., current ? candidate->grid_ : candidate->recent_grid_, candidate->grid_start_, current ? candidate->grid_length_ : 0, source};
                          value.available = value.available && !value.text.isEmpty ();
                        }
                      else if ((condition.field_ == Field::Distance || condition.field_ == Field::Bearing) && candidate)
                        value = location_value (context, *candidate, condition);
                      else if (condition.field_ == Field::Watchlist && candidate)
                        {
                          auto const match = watchlist_match (context, *candidate, condition.values_, geographic_candidate);
                          value = boolean_value (match == Truth::Unknown ? std::optional<bool> {} : std::optional<bool> {match == Truth::True});
                          value.provenance = {FactSource::User, QObject::tr ("Profile watchlists"), context.reception_utc_};
                        }
                      else if (call_field && candidate)
                        {
                          value = candidate_value (context, *field_candidate, condition.field_);
                          if (value.provenance.source_ == FactSource::Unknown)
                            {
                              value.provenance = field_candidate->provenance_.value (condition.field_);
                              if (condition.field_ == Field::ReportedGrid && value.provenance.source_ == FactSource::Unknown)
                                value.provenance = candidate->provenance_.value (Field::Grid);
                            }
                        }
                      else if (!call_field)
                        {value = context_value (context, condition.field_); value.provenance = context.provenance_.value (condition.field_);}
                      facts.insert (key, value);
                    }
                  auto const& value = facts[key];
                  provenance = value.provenance;
                  coverage = value.coverage;
                  if (!value.available && condition.operator_ != Operator::IsPresent && condition.operator_ != Operator::IsMissing) output.truth = Truth::Unknown;
                  else if (condition.field_ == Field::Watchlist)
                    output.truth = ((value.text == QStringLiteral ("true")) != condition.negated_) ? Truth::True : Truth::False;
                  else if (condition.operator_ == Operator::GridWithin || condition.operator_ == Operator::GridIntersects)
                    {
                      output.truth = grid_matches (condition, value.text);
                      if (condition.negated_ && output.truth != Truth::Unknown) output.truth = output.truth == Truth::True ? Truth::False : Truth::True;
                    }
                  else output.truth = condition_matches (condition, value, regex, compiled.rule_.case_sensitive_) ? Truth::True : Truth::False;
                  if (output.truth == Truth::True)
                    {CharacterOccupancy occupancy; append_condition_matches (&output.spans, &occupancy, condition, value, regex);}
                }
              else
                {
                  output.truth = node.kind_ == Expression::Kind::Any ? Truth::False : Truth::True;
                  for (auto const& child : node.children_)
                    {
                      auto const evaluated = evaluate_node (child);
                      if (node.kind_ == Expression::Kind::Not)
                        output.truth = evaluated.truth == Truth::Unknown ? Truth::Unknown : evaluated.truth == Truth::True ? Truth::False : Truth::True;
                      else if (node.kind_ == Expression::Kind::All)
                        {
                          if (evaluated.truth == Truth::False) output.truth = Truth::False;
                          else if (evaluated.truth == Truth::Unknown && output.truth == Truth::True) output.truth = Truth::Unknown;
                        }
                      else
                        {
                          if (evaluated.truth == Truth::True) output.truth = Truth::True;
                          else if (evaluated.truth == Truth::Unknown && output.truth == Truth::False) output.truth = Truth::Unknown;
                        }
                      if (evaluated.truth == Truth::True && node.kind_ != Expression::Kind::Not) output.spans.append (evaluated.spans);
                    }
                  if (output.truth != Truth::True) output.spans.clear ();
                }
              if (include_diagnostics || retain_matched_evidence)
                {
                  if (candidate_evidence.size () >= remaining_evidence) evidence_overflow = true;
                  else candidate_evidence << Explanation {rule_index, candidate_index, node_id, output.truth, node.condition_.field_, provenance, node.kind_, node.kind_ == Expression::Kind::Predicate && node.condition_.field_ == Field::History, explanation_history, explanation_subject, coverage};
                }
              return output;
            };
            auto const outcome = evaluate_node (compiled.root_);
            auto const copies = int (include_diagnostics) + int (retain_matched_evidence && outcome.truth == Truth::True);
            if (copies && (evidence_overflow || candidate_evidence.size () > remaining_evidence / copies))
              {fail_evidence_limit (); return result;}
            if (include_diagnostics) result.explanations_.append (candidate_evidence);
            if (retain_matched_evidence && outcome.truth == Truth::True) result.matched_evidence_.append (candidate_evidence);
            if (outcome.truth == Truth::True)
              {
                RuleMatch match; match.rule_index_ = rule_index; match.rule_id_ = match_rule_id (compiled.rule_, rule_index); match.candidate_index_ = candidate_index;
                CharacterOccupancy occupancy;
                for (auto const& span : outcome.spans) append_span (&match.spans_, &occupancy, span.start_, span.length_);
                result.matches_ << match; result.matched_ = true;
              }
            if (include_diagnostics)
              {
                if (result.diagnostics_.size () >= options.maximum_explanations_) {fail_evidence_limit (); return result;}
                result.diagnostics_ << rule_name (compiled.rule_) + (outcome.truth == Truth::True ? QObject::tr (": matched") : outcome.truth == Truth::Unknown ? QObject::tr (": unknown") : QObject::tr (": no match"));
              }
          }
      }
    return result;
  }

  bool operator == (Condition const& lhs, Condition const& rhs)
  {
    return lhs.field_ == rhs.field_ && lhs.operator_ == rhs.operator_ && lhs.role_ == rhs.role_
      && lhs.values_ == rhs.values_ && qFuzzyCompare (lhs.minimum_ + 1., rhs.minimum_ + 1.)
      && qFuzzyCompare (lhs.maximum_ + 1., rhs.maximum_ + 1.) && lhs.has_minimum_ == rhs.has_minimum_
      && lhs.has_maximum_ == rhs.has_maximum_ && lhs.negated_ == rhs.negated_
      && lhs.has_rectangle_ == rhs.has_rectangle_ && lhs.rectangle_.west_ == rhs.rectangle_.west_ && lhs.rectangle_.east_ == rhs.rectangle_.east_
      && lhs.rectangle_.south_ == rhs.rectangle_.south_ && lhs.rectangle_.north_ == rhs.rectangle_.north_
      && lhs.entities_ == rhs.entities_ && lhs.subdivisions_ == rhs.subdivisions_ && lhs.maximum_age_seconds_ == rhs.maximum_age_seconds_
      && lhs.history_ == rhs.history_;
  }

  RuleDefinitions definitions_for (HighlightingRuleItems const& rules)
  {
    RuleDefinitions result;
    for (auto const& rule : rules) result << static_cast<RuleDefinition const&> (rule);
    return result;
  }

  bool operator == (Expression const& lhs, Expression const& rhs)
  {
    return lhs.kind_ == rhs.kind_ && lhs.condition_ == rhs.condition_ && lhs.children_ == rhs.children_;
  }

  bool operator == (RuleDefinition const& lhs, RuleDefinition const& rhs)
  {
    return lhs.id_ == rhs.id_ && lhs.name_ == rhs.name_ && lhs.pattern_ == rhs.pattern_ && lhs.mode_ == rhs.mode_
      && lhs.simple_match_ == rhs.simple_match_ && lhs.condition_logic_ == rhs.condition_logic_ && lhs.enabled_ == rhs.enabled_
      && lhs.case_sensitive_ == rhs.case_sensitive_ && lhs.conditions_ == rhs.conditions_ && lhs.expression_ == rhs.expression_;
  }

  bool operator == (HighlightingRule const& lhs, HighlightingRule const& rhs)
  {
    return static_cast<RuleDefinition const&> (lhs) == static_cast<RuleDefinition const&> (rhs)
      && lhs.color_ == rhs.color_ && lhs.wanted_ == rhs.wanted_;
  }

  bool validate (RuleDefinition const& rule, QString * error)
  {
    RuleSet rules {RuleDefinitions {rule}};
    if (!rules.valid ())
      {
        if (error) *error = rules.errors ().value (0);
        return false;
      }
    return true;
  }

  bool validate (HighlightingRule const& rule, QString * error)
  {
    return validate (static_cast<RuleDefinition const&> (rule), error);
  }

  HighlightingRuleItems ensure_rule_ids (HighlightingRuleItems rules)
  {
    for (auto& rule : rules)
      if (rule.id_.isEmpty ()) rule.id_ = QUuid::createUuid ().toString (QUuid::WithoutBraces);
    return rules;
  }

  BoundRule bound_rule (HighlightingRule const& rule)
  {
    BoundRule result;
    static_cast<RuleDefinition&> (result) = static_cast<RuleDefinition const&> (rule);
    if (rule.color_ != Color::None)
      {
        RuleAction action;
        action.kind_ = ActionKind::HighlightSpan;
        action.color_ = rule.color_;
        result.actions_ << action;
      }
    if (rule.wanted_)
      {
        RuleAction action;
        action.kind_ = ActionKind::Alert;
        action.wanted_ = true;
        result.actions_ << action;
      }
    return result;
  }

  HighlightingRule highlighting_rule (BoundRule const& rule)
  {
    HighlightingRule result;
    static_cast<RuleDefinition&> (result) = static_cast<RuleDefinition const&> (rule);
    result.color_ = Color::None;
    result.wanted_ = false;
    for (auto const& action : rule.actions_)
      {
        if (action.kind_ == ActionKind::HighlightSpan) result.color_ = action.color_;
        else if (action.kind_ == ActionKind::Alert) result.wanted_ = action.wanted_;
      }
    return result;
  }

  RuleDefinitions definitions_for (BoundRules const& rules)
  {
    RuleDefinitions result;
    for (auto const& rule : rules) result << static_cast<RuleDefinition const&> (rule);
    return result;
  }

  namespace
  {
    int bound_rule_index (BoundRules const& rules, RuleMatch const& match)
    {
      for (auto index = 0; index < rules.size (); ++index)
        if (!match.rule_id_.isEmpty () && match.rule_id_ == match_rule_id (rules.at (index), index))
          {
            return index;
          }
      return match.rule_index_;
    }
  }

  HighlightEvaluation apply_span_highlights (BoundRules const& rules,
                                             Evaluation const& evaluation,
                                             bool orange_enabled,
                                             bool blue_enabled)
  {
    HighlightEvaluation result;
    CharacterOccupancy occupancy;
    for (auto const& match : evaluation.matches_)
      {
        auto const rule_index = bound_rule_index (rules, match);
        if (rule_index < 0 || rule_index >= rules.size ()) continue;
        auto const& rule = rules.at (rule_index);
        // A disabled legacy color suppresses the whole rule, including its alert.
        bool rule_disabled {false};
        for (auto const& action : rule.actions_)
          if (action.kind_ == ActionKind::HighlightSpan
              && ((action.color_ == Color::Orange && !orange_enabled)
                  || (action.color_ == Color::Blue && !blue_enabled)))
            {
              rule_disabled = true;
              break;
            }
        if (rule_disabled) continue;
        for (auto const& action : rule.actions_)
          {
            if (action.kind_ == ActionKind::Alert)
              {
                result.wanted_ = result.wanted_ || action.wanted_;
                continue;
              }
            if (action.kind_ != ActionKind::HighlightSpan || action.color_ == Color::None) continue;
            for (auto const& span : match.spans_)
              if (occupancy.try_claim (span.start_, span.length_))
                result.matches_ << HighlightMatch {span.start_, span.length_, action.color_};
          }
      }
    return result;
  }

  CallHighlightEvaluation apply_call_highlights (BoundRules const& rules,
                                                 Evaluation const& evaluation,
                                                 DecodeContext const& context)
  {
    CallHighlightEvaluation result;
    for (auto const& match : evaluation.matches_)
      {
        auto const rule_index = bound_rule_index (rules, match);
        if (rule_index < 0 || rule_index >= rules.size ()) continue;
        auto const& rule = rules.at (rule_index);
        QString callsign;
        if (match.candidate_index_ >= 0 && match.candidate_index_ < context.calls_.size ())
          callsign = context.calls_.at (match.candidate_index_).full_callsign_;
        callsign.remove (QChar {'<'}).remove (QChar {'>'});
        for (auto const& action : rule.actions_)
          {
            if (action.kind_ == ActionKind::Alert)
              {
                result.wanted_ = result.wanted_ || action.wanted_;
                continue;
              }
            if (action.kind_ != ActionKind::HighlightCall || callsign.isEmpty ()) continue;
            result.matches_ << CallHighlightMatch {callsign, action.background_, action.foreground_, action.repeat_};
          }
      }
    return result;
  }

  HighlightEvaluation apply_highlighting (HighlightingRuleItems const& rules,
                                          Evaluation const& evaluation,
                                          bool orange_enabled,
                                          bool blue_enabled)
  {
    BoundRules bound;
    bound.reserve (rules.size ());
    for (auto const& rule : rules) bound << bound_rule (rule);
    return apply_span_highlights (bound, evaluation, orange_enabled, blue_enabled);
  }

  bool matches_keywords (DecodeContext const& context, bool use_payload_word, QStringList const& keywords)
  {
    if (use_payload_word && !context.has_payload_word_) return false;
    return matches_literal (use_payload_word ? context.payload_word_ : context.message_, keywords, use_payload_word, Qt::CaseSensitive);
  }

  QColor background_color (Color color)
  {
    switch (color)
      {
      case Color::Orange: return {225, 75, 0};
      case Color::Blue: return {0, 100, 255};
      case Color::None: break;
      }
    return {};
  }

  QColor foreground_color (Color color)
  {
    return color == Color::None ? QColor {} : QColor {Qt::white};
  }

  QString field_name (Field field)
  {
    switch (field)
      {
      case Field::Message: return QObject::tr ("Message");
      case Field::Callsign: return QObject::tr ("Callsign");
      case Field::FullCallsign: return QObject::tr ("Full callsign");
      case Field::CallsignPrefix: return QObject::tr ("Callsign prefix");
      case Field::Grid: return QObject::tr ("Grid");
      case Field::DXCCEntity: return QObject::tr ("DXCC entity");
      case Field::DXCCPrefix: return QObject::tr ("DXCC prefix");
      case Field::Continent: return QObject::tr ("Continent");
      case Field::CQZone: return QObject::tr ("CQ zone");
      case Field::ITUZone: return QObject::tr ("ITU zone");
      case Field::Band: return QObject::tr ("Band");
      case Field::Mode: return QObject::tr ("Mode");
      case Field::RFFrequency: return QObject::tr ("RF frequency (Hz)");
      case Field::AudioFrequency: return QObject::tr ("Audio offset (Hz)");
      case Field::SNR: return QObject::tr ("SNR (dB)");
      case Field::DT: return QObject::tr ("DT (s)");
      case Field::StandardMessage: return QObject::tr ("Standard message");
      case Field::CountryName: return QObject::tr ("Country name");
      case Field::WorkedBefore: return QObject::tr ("Worked before on band");
      case Field::WorkedToday: return QObject::tr ("Worked today");
      case Field::Ignored: return QObject::tr ("Ignored");
      case Field::PayloadWord: return QObject::tr ("Payload word");
      case Field::History: return QObject::tr ("History");
      case Field::DXCCIdentity: return QObject::tr ("DXCC identity");
      case Field::Subdivision: return QObject::tr ("State or province");
      case Field::ReportedGrid: return QObject::tr ("Reported grid");
      case Field::RecentDecodedGrid: return QObject::tr ("Recent decoded grid");
      case Field::LoTWListed: return QObject::tr ("LoTW directory listing");
      case Field::LoTWUploadAge: return QObject::tr ("LoTW upload age in UTC days");
      case Field::CallingCQ: return QObject::tr ("Calling CQ");
      case Field::DirectedCQ: return QObject::tr ("Directed CQ");
      case Field::AddressedToMe: return QObject::tr ("Addressed to me");
      case Field::FinishingQso: return QObject::tr ("Finishing a QSO");
      case Field::AbsoluteDT: return QObject::tr ("Absolute DT (s)");
      case Field::Distance: return QObject::tr ("Estimated distance (km)");
      case Field::Bearing: return QObject::tr ("Estimated bearing (degrees)");
      case Field::Watchlist: return QObject::tr ("On watchlist");
      }
    return {};
  }

  QString operator_name (Operator operation)
  {
    switch (operation)
      {
      case Operator::EqualsAny: return QObject::tr ("equals any");
      case Operator::ContainsToken: return QObject::tr ("contains token");
      case Operator::StartsWith: return QObject::tr ("starts with");
      case Operator::Regex: return QObject::tr ("regular expression (advanced)");
      case Operator::Range: return QObject::tr ("is in range");
      case Operator::IsPresent: return QObject::tr ("is present");
      case Operator::IsMissing: return QObject::tr ("is missing");
      case Operator::Contains: return QObject::tr ("contains");
      case Operator::GridWithin: return QObject::tr ("within grid region");
      case Operator::GridIntersects: return QObject::tr ("intersects grid region");
      }
    return {};
  }

  QString call_role_name (CallRole role)
  {
    switch (role)
      {
      case CallRole::Any: return QObject::tr ("any");
      case CallRole::CQ: return QObject::tr ("CQ");
      case CallRole::Target: return QObject::tr ("target");
      }
    return {};
  }

  QString rule_summary (RuleDefinition const& rule)
  {
    if (rule.conditions_.isEmpty ()) return rule.pattern_;
    QStringList conditions;
    for (auto const& condition : rule.conditions_)
      {
        auto value = condition.operator_ == Operator::Range
          ? QStringLiteral ("%1..%2").arg (condition.has_minimum_ ? QString::number (condition.minimum_) : QStringLiteral ("-∞"), condition.has_maximum_ ? QString::number (condition.maximum_) : QStringLiteral ("∞"))
          : condition.values_.join (QStringLiteral (", "));
        auto role = is_call_field (condition.field_) ? QStringLiteral (" [%1]").arg (call_role_name (condition.role_)) : QString {};
        conditions << QStringLiteral ("%1%2 %3%4 %5").arg (field_name (condition.field_)).arg (role).arg (condition.negated_ ? QObject::tr ("NOT ") : QString {}).arg (operator_name (condition.operator_)).arg (value);
      }
    return conditions.join (rule.condition_logic_ == ConditionLogic::Any ? QStringLiteral (" OR ") : QStringLiteral (" AND "));
  }

  bool is_call_field (Field field)
  {
    return field == Field::Callsign || field == Field::FullCallsign || field == Field::CallsignPrefix || field == Field::Grid
      || field == Field::DXCCEntity || field == Field::DXCCPrefix || field == Field::Continent || field == Field::CQZone || field == Field::ITUZone
      || field == Field::DXCCIdentity || field == Field::Subdivision || field == Field::ReportedGrid || field == Field::RecentDecodedGrid
      || field == Field::LoTWListed || field == Field::LoTWUploadAge
      || field == Field::Distance || field == Field::Bearing || field == Field::Watchlist
      || field == Field::CountryName || field == Field::WorkedBefore || field == Field::WorkedToday || field == Field::Ignored || field == Field::History;
  }

  bool is_numeric_field (Field field)
  {
    return field == Field::LoTWUploadAge || field == Field::CQZone || field == Field::ITUZone || field == Field::RFFrequency || field == Field::AudioFrequency || field == Field::SNR || field == Field::DT
      || field == Field::AbsoluteDT || field == Field::Distance || field == Field::Bearing;
  }

  bool looks_like_grid_token (QString const& text)
  {
    static QRegularExpression const grid_re {QStringLiteral (R"(\A[A-Ra-r]{2}[0-9]{2}(?:[A-Xa-x]{2})?\z)")};
    return grid_re.match (text).hasMatch ();
  }

  int message_token_start (QString const& message, QString const& token, int from)
  {
    if (token.isEmpty ()) return -1;
    auto start = message.indexOf (token, from);
    while (start >= 0)
      {
        auto const end = start + token.size ();
        if ((start == 0 || message.at (start - 1).isSpace ())
            && (end == message.size () || message.at (end).isSpace ())) return start;
        start = message.indexOf (token, start + 1);
      }
    return -1;
  }

  DecodeContext context_for_message (QString const& message)
  {
    DecodeContext result;
    result.message_ = message;
    QRegularExpression call_re {QStringLiteral (R"((?<![A-Z0-9/])(?=[A-Z0-9/]{2,}(?![A-Z0-9/]))(?=[A-Z0-9/]*[0-9])[A-Z0-9/]{2,}(?![A-Z0-9/]))")};
    auto iterator = call_re.globalMatch (message.toUpper ());
    while (iterator.hasNext ())
      {
        auto const match = iterator.next ();
        CallCandidate candidate;
        candidate.full_callsign_ = match.captured ();
        if (looks_like_grid_token (candidate.full_callsign_)) continue;
        candidate.callsign_ = candidate.full_callsign_;
        candidate.call_start_ = match.capturedStart ();
        candidate.call_length_ = match.capturedLength ();
        auto const digit = candidate.full_callsign_.indexOf (QRegularExpression {QStringLiteral ("[0-9]")});
        candidate.prefix_ = digit >= 0 ? candidate.full_callsign_.left (digit + 1) : candidate.full_callsign_.left (1);
        result.calls_ << candidate;
      }

    static QRegularExpression const cq_re {
      QStringLiteral (R"(\A(?:CQ|DE|QRZ)(?:\s+(?:DX|[A-Z]{1,4}|[0-9]{3}))?\s+([A-Z0-9/]+))"),
      QRegularExpression::CaseInsensitiveOption};
    auto const cq_match = cq_re.match (message);
    if (cq_match.hasMatch ())
      {
        auto const start = cq_match.capturedStart (1);
        auto const end = start + cq_match.capturedLength (1);
        for (auto& candidate : result.calls_)
          if (candidate.call_start_ == start && candidate.call_start_ + candidate.call_length_ == end)
            {
              candidate.is_cq_ = true;
              candidate.is_target_ = true;
            }
      }
    else if (!result.calls_.isEmpty ())
      {
        result.calls_[result.calls_.size () > 1 ? 1 : 0].is_target_ = true;
      }

    static QRegularExpression const grid_re {
      QStringLiteral (R"(\b([A-Ra-r]{2}[0-9]{2}(?:[A-Xa-x]{2})?)\b)")};
    auto grid_iterator = grid_re.globalMatch (message);
    while (grid_iterator.hasNext ())
      {
        auto const match = grid_iterator.next ();
        auto const grid = match.captured (1).toUpper ();
        for (auto& candidate : result.calls_)
          if (candidate.is_target_ && candidate.grid_.isEmpty ()
              && candidate.call_start_ + candidate.call_length_ <= match.capturedStart (1))
            {
              candidate.grid_ = grid;
              candidate.grid_start_ = match.capturedStart (1);
              candidate.grid_length_ = grid.size ();
              break;
            }
      }
    for (auto const& candidate : result.calls_)
      if (candidate.is_target_)
        {
          result.legacy_sender_ = message.mid (candidate.call_start_, candidate.call_length_);
          result.legacy_exchange_ = candidate.grid_;
          break;
        }
    return result;
  }

  bool matchesCallsignPrefix (QString const& configured_entries, QString const& call)
  {
    RuleDefinition rule;
    rule.simple_match_ = SimpleMatch::LegacyList;
    rule.pattern_ = configured_entries;
    DecodeContext context;
    context.message_ = call;
    context.legacy_sender_ = call;
    return RuleSet {{rule}}.evaluate (context, false).matched_;
  }

  bool matchesDirectionalCall (QString const& configured_entries, QString const& directional_call)
  {
    auto const wanted = directional_call.trimmed ();
    if (wanted.isEmpty ()) return false;
    for (auto const& entry : configured_entries.split (','))
      if (entry.trimmed ().compare (wanted, Qt::CaseInsensitive) == 0) return true;
    return false;
  }

  HighlightingRuleItems parseLegacyEntries (QString const& configured_entries, Color color, bool wanted)
  {
    if (configured_entries.isEmpty ()) return {};
    HighlightingRule rule;
    rule.name_ = QObject::tr ("Legacy highlighting list");
    rule.pattern_ = configured_entries;
    rule.simple_match_ = SimpleMatch::LegacyList;
    rule.color_ = color;
    rule.wanted_ = wanted;
    return {rule};
  }

  QString serializeLegacyEntries (HighlightingRuleItems const& rules, Color color)
  {
    QString result;
    bool prefix_group_active {false};
    for (auto const& rule : rules)
      {
        if (rule.mode_ != PatternMode::Simple || rule.simple_match_ == SimpleMatch::DirectionalCQ
            || rule.color_ != color || !rule.conditions_.isEmpty ()) continue;
        auto pattern = rule.pattern_.trimmed ();
        if (rule.simple_match_ == SimpleMatch::LegacyList)
          {
            if (!result.isEmpty () && !result.endsWith (',')) result += ',';
            result += rule.pattern_;
            prefix_group_active = false;
            continue;
          }
        if (pattern.isEmpty ()) continue;
        if (pattern.startsWith (QChar {';'}))
          {
            auto const prefix_end = pattern.indexOf (QChar {';'}, 1);
            if (prefix_end > 1 && !pattern.mid (1, prefix_end - 1).contains (QChar {'*'}))
              {
                if (!prefix_group_active && !result.isEmpty () && result.back () != QChar {','}) result += QChar {','};
                result += pattern.mid (1);
                prefix_group_active = true;
              }
            else
              {
                if (!result.isEmpty () && result.back () != QChar {','}) result += QChar {','};
                result += pattern + QChar {','};
                prefix_group_active = false;
              }
          }
        else
          {
            if (!result.isEmpty () && result.back () != QChar {','}) result += QChar {','};
            result += pattern + QChar {','};
            prefix_group_active = false;
          }
      }
    return result;
  }

}
