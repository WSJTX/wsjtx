// -*- Mode: C++ -*-
// Callsign labels for the Wide Graph: which call a decoded JTTY or FT8
// message puts on the waterfall, how long it stays, and where the labels go.
// Header only, Qt core only, so the rules can be unit tested.

#ifndef WATERFALL_CALLS_HPP_
#define WATERFALL_CALLS_HPP_

#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include <algorithm>
#include <functional>
#include <limits>

namespace WaterfallCalls
{
  // Highest priority first: a message that names our call, our own
  // transmission (seen through Duplex or the Moon), a CQ, the rest.
  enum class Kind {Me, Own, Cq, Other};

  struct Label
  {
    QString call;
    float freq {};              // Hz, lowest tone of the signal
    float width {};             // Hz, from the lowest tone to the highest tone
    Kind kind {Kind::Other};
    qint64 id {};               // message id (JTTY), 0 when none
    qint64 heardMs {};          // last update
    qint64 firstMs {};          // first time this message (call) was labelled
    qint64 untilMs {};          // gone after this time
    QString line;               // FT8/FT4: the decoded line, to start a QSO from the label
  };

  // JTTY: 4-GFSK, 31.25 baud, tone spacing 31.25 Hz. A signal's frequency is
  // its lowest tone, so its centre (midway between tones 1 and 2) is 1.5 tone
  // spacings above it. This is the span from the lowest to the highest tone
  // (3 x 31.25 Hz), not the 127 Hz occupied bandwidth, which reaches beyond
  // both outer tones and would put a label about 17 Hz too far to the right.
  constexpr float jttySignalWidth = 3 * 31.25f;
  // A label is dropped this long after the last update of its message.
  constexpr qint64 holdMs = 60000;
  // As for JTTY, the width is the span from the lowest to the highest tone, so
  // that a label is centred on the tones and not on the occupied bandwidth.
  // FT8: 8-GFSK, tone spacing 6.25 Hz: 7 x 6.25 Hz.
  constexpr float ft8SignalWidth = 7 * 6.25f;
  // FT4: 4-GFSK, tone spacing 20.8333 Hz: 3 x 20.8333 Hz.
  constexpr float ft4SignalWidth = 3 * (12000.0f / 576.0f);
  // FT8 label hold: two transmit periods and a little, so a station that
  // calls every other period keeps its label, a gone one does not linger.
  inline qint64 holdForPeriod (double periodSeconds)
  {
    return qint64 ((2.0 * periodSeconds + 5.0) * 1000.0);
  }

  // A callsign: 3 to 11 characters of A-Z 0-9 /, with at least one digit
  // and one letter, and not a 4-character grid square such as JN68.
  inline bool isCallsign (QString const& word)
  {
    static QRegularExpression const re {
      QStringLiteral ("^(?=.*\\d)(?=.*[A-Z])[A-Z0-9/]{3,11}$")};
    static QRegularExpression const grid {QStringLiteral ("^[A-R]{2}\\d{2}$")};
    // Words that look like calls but are not: a band (20M, 40M, 70CM), a power
    // (100W, 1KW) or a report (5NN).
    static QRegularExpression const notCall {
      QStringLiteral ("^(\\d{1,3}(M|CM|MM|W|KW)|\\d[N\\d]{1,2})$")};
    return re.match (word).hasMatch () && !grid.match (word).hasMatch ()
      && !notCall.match (word).hasMatch ();
  }

  // The part of a call that names the station: DL3WDG for DL3WDG/P, EA8/DL3WDG
  // and DL3WDG, so a portable or visiting call counts as the same station.
  inline QString baseCall (QString const& call)
  {
    QString base;
    for (auto const& part : call.split ('/')) {
      bool digit = false, letter = false;
      for (auto const c : part) {
        if (c.isDigit ()) digit = true;
        else if (c.isLetter ()) letter = true;
      }
      if (digit && letter && part.size () > base.size ()) base = part;
    }
    return base.isEmpty () ? call : base;
  }

  inline bool sameStation (QString const& a, QString const& b)
  {
    return !a.isEmpty () && !b.isEmpty () && baseCall (a) == baseCall (b);
  }

  inline QString stripBrackets (QString word)
  {
    if (word.startsWith ('<')) word.remove (0, 1);
    if (word.endsWith ('>')) word.chop (1);
    return word;
  }

  struct JttyCall
  {
    QString call;
    Kind kind {Kind::Other};
    bool valid () const {return !call.isEmpty ();}
  };

  // Only these forms are labelled, not every message that names a call:
  //   "CQ [DX] CALL ..."  the first call after CQ
  //   "CALL: text"        the call in front of the colon
  //   "... DE CALL ..."   the call after DE (the sender)
  //   "CALL1 CALL2 ..."   CALL2 (the sender), as in FT8, when there is no DE
  // A call counts only once a word follows it or the message has stopped
  // growing, so a call cut off by the end of the text so far is never shown.
  inline JttyCall jttyCall (QString const& message, bool growing, QString const& myCall)
  {
    auto const text = message.toUpper ().simplified ();
    auto const words = text.isEmpty () ? QStringList {} : text.split (' ');
    JttyCall result;
    if (words.isEmpty ()) return result;
    auto const mine = stripBrackets (myCall.toUpper ());
    bool const cq = words.first () == QLatin1String ("CQ");
    if (cq) {
      for (int i = 1; i < words.size (); ++i) {
        auto const w = stripBrackets (words[i]);
        if (!isCallsign (w)) continue;
        if (i < words.size () - 1 || !growing) result.call = w;
        break;
      }
    } else {
      static QRegularExpression const re {
        QStringLiteral ("^<?([A-Z0-9/]+)>?:")};
      auto const m = re.match (words.first ());
      // "CALL:" alone is the whole text so far: wait for a word after it
      if (m.hasMatch () && isCallsign (m.captured (1))
          && (words.size () > 1 || !growing)) {
        result.call = m.captured (1);
        // addressed to us: our call somewhere after the colon
        for (int i = 1; i < words.size () && !mine.isEmpty (); ++i) {
          if (sameStation (stripBrackets (words[i]), mine)) {
            result.kind = Kind::Me;
            break;
          }
        }
      } else {
        // "... DE CALL": the sender; to us if our call comes before DE
        bool de = false;
        for (int i = 0; i + 1 < words.size (); ++i) {
          if (words[i] != QLatin1String ("DE")) continue;
          auto const w = stripBrackets (words[i + 1]);
          // "DE JOE" signs off with a name: not this form, so keep looking and
          // let a line that opens with two calls still be read as one.
          if (!isCallsign (w)) continue;
          de = true;
          if (i + 2 < words.size () || !growing) {
            result.call = w;
            for (int j = 0; j < i && !mine.isEmpty (); ++j) {
              if (sameStation (stripBrackets (words[j]), mine)) {
                result.kind = Kind::Me;
                break;
              }
            }
          }
          break;
        }
        // "CALL1 CALL2 ...": to CALL1 from CALL2
        if (!de && words.size () >= 2) {
          auto const to = stripBrackets (words[0]);
          auto const from = stripBrackets (words[1]);
          if (isCallsign (to) && isCallsign (from) && (words.size () > 2 || !growing)) {
            result.call = from;
            if (!mine.isEmpty () && sameStation (to, mine)) result.kind = Kind::Me;
          }
        }
      }
    }
    if (!result.valid ()) return result;
    if (sameStation (result.call, mine)) result.kind = Kind::Own;
    else if (cq) result.kind = Kind::Cq;
    return result;
  }

  // FT8, FT4 (and other standard messages): the call that is SENDING.
  //   "CQ [DX|ZONE] CALL grid"   the CQ caller
  //   "TO FROM report|grid|RR73" the second call: the one on the air
  // so a reply to somebody else is labelled with the station that sent it,
  // not the one it is addressed to. `destination`, `sender` and `cq` are the
  // fields parseDecodedMessage () gives (angle brackets already removed).
  // Kinds: addressed to us = Me, sent by us = Own, a CQ = Cq, the rest Other.
  // Hashes that were not resolved ("...") and free text give nothing.
  inline JttyCall messageCall (QString const& destination, QString const& sender,
                               bool cq, QString const& myCall)
  {
    JttyCall result;
    auto const call = sender.toUpper ();
    if (!isCallsign (call)) return result;
    result.call = call;
    auto const mine = stripBrackets (myCall.toUpper ());
    if (!mine.isEmpty () && sameStation (call, mine)) result.kind = Kind::Own;
    else if (!mine.isEmpty () && !cq && sameStation (destination, mine)) result.kind = Kind::Me;
    else if (cq) result.kind = Kind::Cq;
    return result;
  }

  // The labels now on show. Kept per message id: a message that grows
  // replaces its own label, and a live label is gone holdMs after its last
  // update. A WAV file decodes faster than real time, so its labels stay until
  // the next file, or until live decodes start.
  class Board
  {
  public:
    // Switching between live and file decodes drops the other's labels.
    void setFromFile (bool fromFile)
    {
      if (fromFile != fromFile_) entries_.clear ();
      fromFile_ = fromFile;
    }
    bool fromFile () const {return fromFile_;}

    // Returns true if what is shown may have changed.
    bool update (qint64 id, QString const& message, float freq, bool growing,
                 QString const& myCall, qint64 nowMs, float width = jttySignalWidth)
    {
      auto const found = jttyCall (message, growing, myCall);
      if (!found.valid ()) return false;       // an older label of this id stays
      Label label;
      label.call = found.call;
      label.freq = freq;
      label.width = width;
      label.kind = found.kind;
      label.id = id;
      label.heardMs = nowMs;
      auto const old = entries_.constFind (id);
      label.firstMs = old != entries_.constEnd () ? old->firstMs : nowMs;
      label.untilMs = fromFile_ ? std::numeric_limits<qint64>::max () : nowMs + holdMs;
      entries_[id] = label;
      return true;
    }

    // A decoded message of a mode that repeats in fixed periods (FT8). One
    // label per call: the newest decode replaces it. `holdMs` is how long
    // it stays without another decode. Returns true if the label may have
    // changed (false for a message that names no sending call).
    bool updateCall (JttyCall const& found, float freq, qint64 nowMs,
                     qint64 hold, float width = ft8SignalWidth,
                     QString const& line = {})
    {
      if (!found.valid ()) return false;
      Label label;
      label.call = found.call;
      label.freq = freq;
      label.width = width;
      label.kind = found.kind;
      label.heardMs = nowMs;
      label.untilMs = nowMs + hold;
      label.line = line;
      auto const old = byCall_.constFind (found.call);
      label.firstMs = old != byCall_.constEnd () ? old->firstMs : nowMs;
      byCall_[found.call] = label;
      return true;
    }

    // Drops what has expired; true if anything went.
    bool expire (qint64 nowMs)
    {
      bool any = false;
      for (auto it = entries_.begin (); it != entries_.end ();) {
        if (it->untilMs < nowMs) {it = entries_.erase (it); any = true;}
        else ++it;
      }
      for (auto it = byCall_.begin (); it != byCall_.end ();) {
        if (it->untilMs < nowMs) {it = byCall_.erase (it); any = true;}
        else ++it;
      }
      return any;
    }

    bool removeLabels (std::function<bool (Label const&)> const& remove)
    {
      bool changed = false;
      for (auto it = entries_.begin (); it != entries_.end ();)
        {
          if (remove (*it))
            {
              it = entries_.erase (it);
              changed = true;
            }
          else ++it;
        }
      for (auto it = byCall_.begin (); it != byCall_.end ();)
        {
          if (remove (*it))
            {
              it = byCall_.erase (it);
              changed = true;
            }
          else ++it;
        }
      return changed;
    }

    bool removeCalls (std::function<bool (QString const&, Kind)> const& remove)
    {
      return removeLabels ([&remove] (Label const& label) {
        return remove (label.call, label.kind);
      });
    }

    // Priority order: our call, our own transmission, CQs, the rest. One label
    // per call (the newest decode). Within a kind the order is that of first
    // appearance, so two labels that compete for the same place do not swap
    // every time one of their messages is updated.
    QVector<Label> labels (qint64 nowMs)
    {
      expire (nowMs);
      QVector<Label> all;
      for (auto const& e : entries_) all.append (e);
      for (auto const& e : byCall_) all.append (e);
      std::sort (all.begin (), all.end (), [] (Label const& a, Label const& b) {
          if (a.heardMs != b.heardMs) return a.heardMs > b.heardMs;
          return a.id > b.id;
        });                                         // newest first, for one per call
      QVector<Label> out;
      QHash<QString, qint64> first;                 // a call's earliest appearance
      for (auto const& l : all) {
        auto it = first.find (l.call);
        if (it == first.end ()) {first.insert (l.call, l.firstMs); out.append (l);}
        else if (l.firstMs < *it) *it = l.firstMs;
      }
      for (auto& l : out) l.firstMs = first.value (l.call);
      std::stable_sort (out.begin (), out.end (), [] (Label const& a, Label const& b) {
          if (a.kind != b.kind) return int (a.kind) < int (b.kind);
          if (a.firstMs != b.firstMs) return a.firstMs < b.firstMs;
          return a.freq < b.freq;
        });
      return out;
    }

    void clear () {entries_.clear (); byCall_.clear ();}
    bool isEmpty () const {return entries_.isEmpty () && byCall_.isEmpty ();}

  private:
    QHash<qint64, Label> entries_;      // JTTY: by message id
    QHash<QString, Label> byCall_;      // FT8: by call
    bool fromFile_ {};                  // JTTY: labels from a WAV file do not expire
  };

  struct Placed
  {
    int index {};               // into the label list
    int row {};
    double xCentre {};
  };

  // Where the labels go. Labels in priority order (the first wins a
  // place); x(freq) -> pixel; textWidth(call) -> pixels. A label that would
  // overlap one already placed in every row, or whose signal lies off the
  // strip, is left out; one that sticks out at an edge is pushed back in.
  inline QVector<Placed> place (QVector<Label> const& labels,
                                std::function<double (double)> const& x,
                                std::function<double (QString const&)> const& textWidth,
                                double width, int rows = 2, double gap = 4.0)
  {
    QVector<QVector<QPair<double, double>>> taken (rows);
    QVector<Placed> out;
    for (int i = 0; i < labels.size (); ++i) {
      auto const& l = labels[i];
      double xc = x (l.freq + l.width / 2.0);
      double const half = textWidth (l.call) / 2.0;
      double a = xc - half, b = xc + half;
      if (xc < 0 || xc > width) continue;            // signal off the strip
      double const shift = std::max (0.0, -a) - std::max (0.0, b - width);
      a += shift; b += shift; xc += shift;
      for (int r = 0; r < rows; ++r) {
        bool free = true;
        for (auto const& t : taken[r]) {
          if (!(b + gap <= t.first || a - gap >= t.second)) {free = false; break;}
        }
        if (free) {
          taken[r].append ({a, b});
          out.append ({i, r, xc});
          break;
        }
      }
    }
    return out;
  }
}

#endif
