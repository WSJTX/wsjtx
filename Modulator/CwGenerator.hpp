// -*- Mode: C++ -*-
// Keyed, shaped audio tone for CW: one character at a time, so text can be
// sent as it is typed. Qt core only, so the timing and the envelope can be
// unit tested without a sound device.

#ifndef CW_GENERATOR_HPP_
#define CW_GENERATOR_HPP_

#include <QChar>
#include <QString>
#include <QVector>

#include <cmath>

namespace Cw
{
  // PARIS timing. A dit is one unit; a dah three. Elements within a character
  // are separated by one unit, characters by three, words by seven.
  constexpr double unitsPerDit = 1.0;
  constexpr double unitsPerDah = 3.0;
  constexpr double unitsBetweenElements = 1.0;
  constexpr double unitsBetweenCharacters = 3.0;
  constexpr double unitsBetweenWords = 7.0;

  // The table lib/morse.f90 carries, plus the punctuation a QSO needs. The
  // Fortran covers only letters, digits and '/', and drops the whole message
  // on anything else.
  inline QString elements (QChar c)
  {
    switch (c.toUpper ().unicode ())
      {
      case '0': return QStringLiteral ("-----");
      case '1': return QStringLiteral (".----");
      case '2': return QStringLiteral ("..---");
      case '3': return QStringLiteral ("...--");
      case '4': return QStringLiteral ("....-");
      case '5': return QStringLiteral (".....");
      case '6': return QStringLiteral ("-....");
      case '7': return QStringLiteral ("--...");
      case '8': return QStringLiteral ("---..");
      case '9': return QStringLiteral ("----.");
      case 'A': return QStringLiteral (".-");
      case 'B': return QStringLiteral ("-...");
      case 'C': return QStringLiteral ("-.-.");
      case 'D': return QStringLiteral ("-..");
      case 'E': return QStringLiteral (".");
      case 'F': return QStringLiteral ("..-.");
      case 'G': return QStringLiteral ("--.");
      case 'H': return QStringLiteral ("....");
      case 'I': return QStringLiteral ("..");
      case 'J': return QStringLiteral (".---");
      case 'K': return QStringLiteral ("-.-");
      case 'L': return QStringLiteral (".-..");
      case 'M': return QStringLiteral ("--");
      case 'N': return QStringLiteral ("-.");
      case 'O': return QStringLiteral ("---");
      case 'P': return QStringLiteral (".--.");
      case 'Q': return QStringLiteral ("--.-");
      case 'R': return QStringLiteral (".-.");
      case 'S': return QStringLiteral ("...");
      case 'T': return QStringLiteral ("-");
      case 'U': return QStringLiteral ("..-");
      case 'V': return QStringLiteral ("...-");
      case 'W': return QStringLiteral (".--");
      case 'X': return QStringLiteral ("-..-");
      case 'Y': return QStringLiteral ("-.--");
      case 'Z': return QStringLiteral ("--..");
      case '/': return QStringLiteral ("-..-.");
      case '?': return QStringLiteral ("..--..");
      case '.': return QStringLiteral (".-.-.-");
      case ',': return QStringLiteral ("--..--");
      case '-': return QStringLiteral ("-....-");
      case '=': return QStringLiteral ("-...-");    // BT
      case '+': return QStringLiteral (".-.-.");    // AR
      case ':': return QStringLiteral ("---...");
      default:  return QString {};
      }
  }

  inline bool sendable (QChar c)
  {
    return c == QLatin1Char (' ') || !elements (c).isEmpty ();
  }

  // Generates the audio. Phase and the unit clock both persist across calls,
  // so characters appended one at a time sound the same as a whole message
  // generated at once: no click at a boundary, no drift in the element
  // lengths. The tone may be retuned between characters, which is how
  // Doppler is tracked within an over.
  class Generator
  {
  public:
    explicit Generator (double sampleRateHz = 48000.0)
      : sampleRate_ {sampleRateHz}
    {
      setWpm (20.0);
    }

    void setWpm (double wpm)
    {
      wpm_ = wpm > 0.0 ? wpm : 1.0;
      unitSamples_ = sampleRate_ * 1.2 / wpm_;
    }

    void setToneHz (double hz) {toneHz_ = hz;}
    // Rise and fall of each element edge. Keeps the keying clicks down; 4 ms
    // is unobtrusive at any speed this mode offers.
    void setRiseMs (double ms) {riseMs_ = ms > 0.0 ? ms : 0.0;}
    void setAmplitude (double a) {amplitude_ = a;}

    double wpm () const {return wpm_;}
    double toneHz () const {return toneHz_;}
    double unitSamples () const {return unitSamples_;}

    // Silence long enough to hold the key up between characters, and the
    // sound of one character. Returns false, having appended nothing, for a
    // character with no Morse form: one bad character must not cost the
    // message, as it does in lib/morse.f90.
    bool appendCharacter (QChar c, QVector<qint16>& out)
    {
      if (c == QLatin1Char (' '))
        {
          appendGap (unitsBetweenWords - unitsBetweenCharacters, out);
          return true;
        }
      auto const marks = elements (c);
      if (marks.isEmpty ()) return false;
      for (int i = 0; i < marks.size (); ++i)
        {
          appendMark (marks.at (i) == QLatin1Char ('-') ? unitsPerDah : unitsPerDit, out);
          if (i + 1 < marks.size ()) appendGap (unitsBetweenElements, out);
        }
      appendGap (unitsBetweenCharacters, out);
      return true;
    }

    // Samples one character occupies, including the gap that follows it,
    // without generating them. For the Characters: n/m estimate.
    qint64 characterSamples (QChar c) const
    {
      if (c == QLatin1Char (' '))
        return qint64 (std::llround ((unitsBetweenWords - unitsBetweenCharacters) * unitSamples_));
      auto const marks = elements (c);
      if (marks.isEmpty ()) return 0;
      double units = unitsBetweenCharacters;
      for (int i = 0; i < marks.size (); ++i)
        {
          units += marks.at (i) == QLatin1Char ('-') ? unitsPerDah : unitsPerDit;
          if (i + 1 < marks.size ()) units += unitsBetweenElements;
        }
      return qint64 (std::llround (units * unitSamples_));
    }

    // Key-up time with nothing to send. Rounded against the same residue as
    // everything else, so bridging a typing pause does not shift the timing of
    // the characters that follow it.
    void appendSilence (double units, QVector<qint16>& out) {appendGap (units, out);}

    qint64 silenceSamples (double units) const
    {
      return qint64 (std::llround (units * unitSamples_));
    }

    // Starts the next character's timing afresh. Used when a transmission
    // ends, so the next one does not inherit a part-used unit.
    void reset () {phase_ = 0.0; residue_ = 0.0;}

  private:
    // Element lengths are rounded against a running residue rather than
    // individually, so a fractional unit does not accumulate into a drift
    // over a long over.
    qint64 take (double units)
    {
      residue_ += units * unitSamples_;
      auto const n = qint64 (std::floor (residue_));
      residue_ -= double (n);
      return n;
    }

    void appendMark (double units, QVector<qint16>& out)
    {
      auto const count = take (units);
      auto const ramp = qint64 (std::llround (riseMs_ * 0.001 * sampleRate_));
      auto const edge = std::min (ramp, count / 2);
      auto const step = 2.0 * M_PI * toneHz_ / sampleRate_;
      for (qint64 i = 0; i < count; ++i)
        {
          double gain = 1.0;
          if (edge > 0)
            {
              if (i < edge) gain = 0.5 * (1.0 - std::cos (M_PI * double (i) / double (edge)));
              else if (i >= count - edge)
                gain = 0.5 * (1.0 - std::cos (M_PI * double (count - 1 - i) / double (edge)));
            }
          out.append (qint16 (std::llround (amplitude_ * gain * std::sin (phase_) * 32767.0)));
          phase_ += step;
          if (phase_ > 2.0 * M_PI) phase_ -= 2.0 * M_PI;
        }
    }

    void appendGap (double units, QVector<qint16>& out)
    {
      auto const count = take (units);
      for (qint64 i = 0; i < count; ++i) out.append (0);
    }

    double sampleRate_;
    double wpm_ {20.0};
    double unitSamples_ {0.0};
    double toneHz_ {600.0};
    double riseMs_ {4.0};
    double amplitude_ {0.9};
    double phase_ {0.0};
    double residue_ {0.0};
  };
}

#endif // CW_GENERATOR_HPP_
