#include "Radio.hpp"

#include <cmath>
#include <limits>

#include <QString>
#include <QMetaType>
#include <QChar>
#include <QRegularExpression>

namespace Radio
{
  namespace
  {
    double constexpr MHz_factor {1.e6};
    int constexpr frequency_precsion {6};

    // valid callsign alphabet
    QRegularExpression callsign_alphabet_re {R"(^[A-Z0-9/]{3,11}$)"};

    // very loose validation - callsign must contain a letter next to
    // a number
    QRegularExpression valid_callsign_regexp {R"(\d[[:alpha:]]|[[:alpha:]]\d)"};

    // standard callsign
    QRegularExpression strict_standard_callsign_re {R"(^([A-Z][0-9]?|[0-9A-Z][A-Z])[0-9][A-Z]{0,3}$)"};

    // suffixes that are often used and should not be interpreted as a
    // DXCC Entity prefix used as a suffix
    QRegularExpression non_prefix_suffix {R"(\A([0-9AMPQR]|QRP|F[DF]|[AM]M|L[HT]|LGT)\z)"};

    QString callsign_without_operating_suffixes (QString callsign)
    {
      callsign = callsign.toUpper ();
      auto slash_pos = callsign.lastIndexOf ('/');
      while (slash_pos >= 0 && is_operating_suffix (callsign.mid (slash_pos + 1)))
        {
          callsign.truncate (slash_pos);
          slash_pos = callsign.lastIndexOf ('/');
        }
      return callsign;
    }
  }


  Frequency frequency (QVariant const& v, int scale, bool * ok, QLocale const& locale)
  {
    double value {0.};
    if (QMetaType::QString == v.userType ())
      {
        value = locale.toDouble (v.value<QString> (), ok);
      }
    else
      {
        value = v.toDouble ();
        if (ok) *ok = true;
      }
    if (ok && !*ok)
      {
        return value;
      }
    return frequency (value, scale, ok);
  }

  Frequency frequency (double value, int scale, bool * ok)
  {
    value *= std::pow (10., scale);
    auto const exclusive_frequency_limit = std::ldexp (1., std::numeric_limits<Frequency>::digits);
    auto const valid = std::isfinite (value) && value >= 0. && value < exclusive_frequency_limit;
    if (ok) *ok = valid;
    if (!valid)
      {
        return 0;
      }
    return static_cast<Frequency> (std::round (value));
  }

  FrequencyDelta frequency_delta (QVariant const& v, int scale, bool * ok, QLocale const& locale)
  {
    double value {0.};
    if (QMetaType::QString == v.userType ())
      {
        value = locale.toDouble (v.value<QString> (), ok);
      }
    else
      {
        value = v.toDouble ();
        if (ok) *ok = true;
      }
    if (ok && !*ok)
      {
        return value;
      }
    return frequency_delta (value, scale, ok);
  }

  FrequencyDelta frequency_delta (double value, int scale, bool * ok)
  {
    value *= std::pow (10., scale);
    if (ok)
      {
        if (value < static_cast<double>(std::numeric_limits<FrequencyDelta>::min ())
            || value > static_cast<double>(std::numeric_limits<FrequencyDelta>::max ()))
          {
            value = 0.;
            *ok = false;
          }
        else
          {
            *ok = true;
          }
      }
    return std::llround (value);
  }


  QString frequency_MHz_string (Frequency f, int precision, QLocale const& locale)
  {
    return locale.toString (f / MHz_factor, 'f', precision);
  }

  QString frequency_MHz_string (FrequencyDelta d, int precision, QLocale const& locale)
  {
    return locale.toString (d / MHz_factor, 'f', precision);
  }

  QString pretty_frequency_MHz_string (Frequency f, QLocale const& locale)
  {
    auto f_string = locale.toString (f / MHz_factor, 'f', frequency_precsion);
    return f_string.insert (f_string.size () - 3, QChar::Nbsp);
  }

  QString pretty_frequency_MHz_string (double f, int scale, QLocale const& locale)
  {
    auto f_string = locale.toString (f / std::pow (10., scale - 6), 'f', frequency_precsion);
    return f_string.insert (f_string.size () - 3, QChar::Nbsp);
  }

  QString pretty_frequency_MHz_string (FrequencyDelta d, QLocale const& locale)
  {
    auto d_string = locale.toString (d / MHz_factor, 'f', frequency_precsion);
    return d_string.insert (d_string.size () - 3, QChar::Nbsp);
  }

  bool is_standard_callsign (QString const& w)
  {
    static QRegularExpression standard_call_re {
      R"(
        ^\s*                                      # optional leading spaces
        ( [A-Z]{0,2} | [A-Z][0-9] | [0-9][A-Z] )  # part 1
        ( [0-9][A-Z]{0,3} )                       # part 2
        (/R | /P)?                                # optional suffix
        \s*$                                      # optional trailing spaces
      )", QRegularExpression::CaseInsensitiveOption | QRegularExpression::ExtendedPatternSyntaxOption};
    return standard_call_re.match (w).hasMatch ();
  }

  QRegularExpression const& decoded_grid_pattern ()
  {
    static QRegularExpression const pattern {"\\A(?![Rr]{2}73)[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2}){0,1}\\z"};
    return pattern;
  }

  bool is_callsign (QString const& callsign)
  {
    return callsign.contains (valid_callsign_regexp);
  }

  bool is_compound_callsign (QString const& callsign)
  {
    return callsign.contains ('/');
  }

  bool is_operating_suffix (QString const& suffix)
  {
    return non_prefix_suffix.match (suffix.toUpper ()).hasMatch ();
  }

  bool is_77bit_nonstandard_callsign (QString const& callsign)
  {
    return callsign.contains (callsign_alphabet_re)
      && !callsign.contains (strict_standard_callsign_re);
  }

  // Ignore operating suffixes and return the larger callsign component.
  QString base_callsign (QString callsign)
  {
    callsign = callsign_without_operating_suffixes (callsign);
    auto slash_pos = callsign.indexOf ('/');
    if (slash_pos >= 0)
      {
        auto right_size = callsign.size () - slash_pos - 1;
        if (right_size>= slash_pos)
          {
            callsign = callsign.mid (slash_pos + 1);
          }
        else
          {
            callsign = callsign.left (slash_pos);
          }
      }
    return callsign;
  }

  // analyze the callsign and determine the effective prefix, returns
  // the full call if no valid prefix (or prefix as a suffix) is specified
  QString effective_prefix (QString callsign)
  {
    callsign = callsign_without_operating_suffixes (callsign);
    auto prefix = callsign;
    auto slash_pos = callsign.indexOf ('/');
    if (slash_pos >= 0)
      {
        auto right_size = callsign.size () - slash_pos - 1;
        if (right_size >= slash_pos) // native call is longer than
                                     // prefix/suffix algorithm
          {
            prefix = callsign.left (slash_pos);
          }
        else
          {
            prefix = callsign.mid (slash_pos + 1);
          }
      }
    return prefix;
  }

  QString normalize_callsign (QStringView callsign)
  {
    auto trimmed = callsign.trimmed ();
    if (trimmed.size () >= 2 && trimmed.startsWith (QLatin1Char ('<')) && trimmed.endsWith (QLatin1Char ('>')))
      trimmed = trimmed.mid (1, trimmed.size () - 2).trimmed ();
    return trimmed.toString ().toUpper ();
  }

  bool callsign_matches_station (QStringView sender, QStringView target, bool include_portable)
  {
    auto const normalized_sender = normalize_callsign (sender);
    auto const normalized_target = normalize_callsign (target);
    if (normalized_sender.isEmpty () || normalized_target.isEmpty ()) return false;
    if (normalized_sender == normalized_target) return true;
    if (!include_portable) return false;
    auto const sender_parts = normalized_sender.split (QLatin1Char ('/'), Qt::SkipEmptyParts);
    for (auto const& part : sender_parts)
      if (part == normalized_target) return true;
    if (normalized_target.contains (QLatin1Char ('/')))
      {
        auto const target_base = suggested_portable_base (normalized_target);
        if (!target_base.isEmpty () && target_base != normalized_target)
          {
            for (auto const& part : sender_parts)
              if (part == target_base) return true;
          }
      }
    return false;
  }

  QString suggested_portable_base (QString const& callsign,
                                   std::function<bool (QString const&)> const& is_known_prefix)
  {
    auto stripped = callsign_without_operating_suffixes (normalize_callsign (callsign));
    if (stripped.isEmpty ()) return {};
    static QRegularExpression const ascii_part {QStringLiteral (R"(\A[A-Z0-9]+\z)")};
    static QRegularExpression const full_call_shape {QStringLiteral (R"(\A[A-Z0-9]*[A-Z][0-9]+[A-Z]+\z)")};
    auto const is_valid_part = [&] (QString const& part) {
      return !part.isEmpty () && part.size () <= 32
        && ascii_part.match (part).hasMatch () && is_callsign (part);
    };
    auto const slash_pos = stripped.indexOf (QLatin1Char ('/'));
    if (slash_pos < 0) return is_valid_part (stripped) ? stripped : QString {};

    auto const parts = stripped.split (QLatin1Char ('/'), Qt::SkipEmptyParts);
    if (parts.size () == 2)
      {
        auto const& left = parts.at (0);
        auto const& right = parts.at (1);
        bool const left_valid = is_valid_part (left);
        bool const right_valid = is_valid_part (right);
        if (left_valid != right_valid) return left_valid ? left : right;
        if (!left_valid) return {};
        if (is_known_prefix)
          {
            bool const left_prefix = is_known_prefix (left);
            bool const right_prefix = is_known_prefix (right);
            if (left_prefix != right_prefix) return left_prefix ? right : left;
          }
        bool const left_full = full_call_shape.match (left).hasMatch ();
        bool const right_full = full_call_shape.match (right).hasMatch ();
        if (left_full != right_full) return left_full ? left : right;
        auto const base = base_callsign (stripped);
        return is_valid_part (base) ? base : QString {};
      }

    QStringList valid_parts;
    for (auto const& part : parts)
      if (is_valid_part (part) && !valid_parts.contains (part)) valid_parts << part;
    if (valid_parts.isEmpty ()) return {};
    if (valid_parts.size () == 1) return valid_parts.first ();

    if (is_known_prefix)
      {
        QStringList non_prefixes;
        for (auto const& part : valid_parts)
          if (!is_known_prefix (part)) non_prefixes << part;
        if (non_prefixes.size () == 1) return non_prefixes.first ();
        if (!non_prefixes.isEmpty ()) valid_parts = std::move (non_prefixes);
      }

    QStringList full_calls;
    for (auto const& part : valid_parts)
      if (full_call_shape.match (part).hasMatch ()) full_calls << part;
    if (full_calls.size () == 1) return full_calls.first ();
    return {};
  }
}
