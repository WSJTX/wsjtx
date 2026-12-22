// SPDX-License-Identifier: GPL-3.0-or-later
#include "TxLog.hpp"

#include <QStringView>
#include <utility>

namespace
{
  bool hasTime (QStringView text)
  {
    if (text.size () < 9 || text[2] != ':' || text[5] != ':' || text[8] != ',') return false;
    for (int i : {0, 1, 3, 4, 6, 7})
      if (text[i] < '0' || text[i] > '9') return false;
    return true;
  }

  QSet<QString> callsOn (QString const& text, QDate date)
  {
    QSet<QString> calls;
    auto const iso = date.toString (Qt::ISODate);
    if (iso.isEmpty ()) return calls;
    auto const prefix = iso + QLatin1Char (',');
    // A normal record has adjacent start and end timestamps. The field
    // following the first timestamp can itself begin another match.
    for (auto pos = text.indexOf (prefix); pos >= 0; pos = text.indexOf (prefix, pos + prefix.size ()))
      {
        auto const time = pos + prefix.size ();
        if (!hasTime (QStringView {text}.mid (time))) continue;
        auto const start = time + 9;
        auto const end = text.indexOf (QLatin1Char (','), start);
        if (end > start) calls.insert (text.mid (start, end - start));
      }
    return calls;
  }
}

bool TxLog::replaceText (QString text)
{
  if (text_ == text) return false;
  text_ = std::move (text);
  recent_ = {};
  return true;
}

bool TxLog::prepare (QDate todayUtc) const
{
  if (!todayUtc.isValid () || recent_.date == todayUtc) return false;
  recent_ = {todayUtc, callsOn (text_, todayUtc), callsOn (text_, todayUtc.addDays (-1))};
  return true;
}

bool TxLog::workedRecently (QString const& call, QDate todayUtc, bool includeYesterday) const
{
  if (text_.isEmpty () || call.isEmpty () || call == QLatin1String {"..."} || !todayUtc.isValid ()) return false;
  prepare (todayUtc);
  return recent_.today.contains (call) || (includeYesterday && recent_.yesterday.contains (call));
}
