#include "IqDecodeText.hpp"

#include <algorithm>
#include <cmath>

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include "widgets/WaterfallCalls.hpp"

namespace IqDecodeText
{
  int removeStaleDirs (QDir const& root, QStringList const& name_filters, qint64 max_age_s, QDateTime const& now)
  {
    int removed = 0;
    for (auto const& info : root.entryInfoList (name_filters, QDir::Dirs | QDir::NoDotAndDotDot))
      if (info.lastModified ().secsTo (now) > max_age_s && QDir {info.absoluteFilePath ()}.removeRecursively ())
        ++removed;
    return removed;
  }

  QString mainTime (QString const& utc, QString const& mode)
  {
    return utc.size () == 4 && mode == "Q65" ? utc + "00" : utc;
  }

  QString wideLine (QString const& utc, int snr, double dt, double offset_hz, QString const& message)
  {
    return QString {"%1%2%3%4  %5"}.arg (utc).arg (snr, 4).arg (dt, 5, 'f', 1)
      .arg (static_cast<qlonglong> (std::llround (offset_hz)), 7).arg (message);
  }

  void writeWav12k (QString const& path, std::vector<short> const& s)
  {
    QFile f {path};
    if (!f.open (QIODevice::WriteOnly)) return;
    quint32 const n = static_cast<quint32> (s.size () * 2);
    auto w32 = [&] (quint32 v) {f.write (reinterpret_cast<char const *> (&v), 4);};
    auto w16 = [&] (quint16 v) {f.write (reinterpret_cast<char const *> (&v), 2);};
    f.write ("RIFF", 4); w32 (36 + n); f.write ("WAVEfmt ", 8); w32 (16); w16 (1); w16 (1);
    w32 (12000); w32 (24000); w16 (2); w16 (16); f.write ("data", 4); w32 (n);
    f.write (reinterpret_cast<char const *> (s.data ()), static_cast<qint64> (n));
  }

  bool parseLine (QString const& line, int * snr, double * dt, int * audio_hz,
                                QString * message, QString * utc, bool jt65, QString * flags)
  {
  static QRegularExpression const re {R"(^\s*(\d{4,6})\s+(-?\d+)\s+(-?[\d.]+)\s+(\d+)\s+\S+\s+(.*)$)"};
  static QRegularExpression const trailer {R"(\s+q\d+#?\s*$)"};
  auto const m = re.match (line);
  if (!m.hasMatch ()) return false;
  if (utc) *utc = m.captured (1);
  if (snr) *snr = m.captured (2).toInt ();
  if (dt) *dt = m.captured (3).toDouble ();
  if (audio_hz) *audio_hz = m.captured (4).toInt ();
  QString const rest = m.captured (5);
  QString text;
  if (jt65)
    {
      // a 22 character message (jt9 puts an "OOO" for an inverted sync inside it), then, with VHF
      // features, up to three flag characters, which are not part of the message
      text = rest.left (22).trimmed ();
      if (flags) *flags = rest.mid (22).trimmed ();
    }
  else
    {
      text = rest.trimmed ();
      text.remove (trailer);
    }
  if (message) *message = text;
  return true;
  }

  bool jt65FlagsMarkNoise (QString const& flags)
  {
  // "aN": a-priori decode; "dQ" with Q below 3: a deep-search guess of low quality, which jt9
  // also marks with "?" in the message
  if (flags.size () < 2 || !flags.at (1).isDigit ()) return false;
  if (flags.at (0) == QLatin1Char {'a'}) return true;
  return flags.at (0) == QLatin1Char {'d'} && flags.at (1).digitValue () < 3;
  }

  bool plausible (QString const& message, bool allow_unresolved_hash)
  {
  // What the noise of an unwatched channel produces: a-priori guesses (marked
  // "?" or "aN"), hashes that resolved to nothing (unless allowed), and one-word messages.
  static QRegularExpression const ap {R"((\s\?|\sa\d)\s*$)"};
  QString const text = message.trimmed ();
  if (text.isEmpty () || ap.match (text).hasMatch ()) return false;
  QStringList words = text.split (' ', Qt::SkipEmptyParts);
  if (text.contains ("<...>"))
    {
      if (!allow_unresolved_hash) return false;
      // A line with two hashed calls (an EU VHF contest message) names no station, and is
      // the commonest shape of a noise decode that carries hash fields.
      if (words.count (QStringLiteral ("<...>")) > 1) return false;
      words.removeAll (QStringLiteral ("<...>"));
      if (words.size () < 2) return false;
      return std::any_of (words.begin (), words.end (), [] (QString const& w) {return WaterfallCalls::isCallsign (w);});
    }
  return words.size () >= 2;
  }

}
