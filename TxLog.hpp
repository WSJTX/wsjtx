// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TX_LOG_HPP
#define TX_LOG_HPP

#include <QDate>
#include <QSet>
#include <QString>

class TxLog final
{
public:
  bool replaceText (QString text);
  void clear () {replaceText ({});}
  bool containsText (QString const& text) const {return text_.contains (text);}

  bool prepare (QDate todayUtc) const;
  bool workedRecently (QString const& call, QDate todayUtc, bool includeYesterday) const;

private:
  struct RecentCalls
  {
    QDate date;
    QSet<QString> today;
    QSet<QString> yesterday;
  };

  QString text_;
  mutable RecentCalls recent_;
};

#endif
