// -*- Mode: C++ -*-
#ifndef CW_TRANSMIT_HPP_
#define CW_TRANSMIT_HPP_

#include <QRegularExpression>
#include <QString>
#include <QVector>

#include <utility>

#include "Modulator/CwGenerator.hpp"
#include "widgets/JttyMessages.hpp"
#include "widgets/JttyTransmitQueue.hpp"

namespace Cw
{
  // The live-entry thresholds, in Morse units rather than samples, so they
  // track WPM and the operator's lead stays the same number of characters at
  // every speed. The average character over the sendable table, including the
  // gap that follows it, is 13.8 units; 13 is a round number near enough.
  inline constexpr double averageCharacterUnits = 13.0;
  inline constexpr double commitUnits = 2.0 * averageCharacterUnits;
  inline constexpr double fillerUnits = averageCharacterUnits;

  // One segment per character: the shortest unit the operator can hear
  // starting, so it is also the shortest that can be painted.
  // Characters with no Morse form are dropped, as Generator::appendCharacter
  // drops them, and the text records only what was actually sent.
  // afterSpace carries across the commits of one over: a word flushed by a
  // pause has no trailing space, so the next commit's leading space is its
  // word gap. Start it true for a new over: nothing to separate from.
  inline QVector<Jtty::TransmitSegment> segmentText (Generator& generator,
                                                     QString const& text,
                                                     int frequency,
                                                     bool& afterSpace)
  {
    QVector<Jtty::TransmitSegment> segments;
    segments.reserve (text.size ());
    bool& lastWasSpace = afterSpace;
    for (auto const c : text)
      {
        // Morse has one word gap, not several. A macro token that expands to
        // nothing leaves the spaces around it adjacent, and sending both
        // would be heard as a long unexplained pause.
        bool const space = c == QLatin1Char (' ');
        if (space && lastWasSpace) continue;
        Jtty::TransmitSegment segment;
        if (!generator.appendCharacter (c, segment.pcm)) continue;
        if (segment.pcm.isEmpty ()) continue;
        // Only once sent: a dropped character leaves no gap to merge with.
        lastWasSpace = space;
        segment.text = QString {c};
        segment.samples = segment.pcm.size ();
        segment.frequency = frequency;
        segments.append (std::move (segment));
      }
    return segments;
  }

  inline QVector<Jtty::TransmitSegment> segmentText (Generator& generator,
                                                     QString const& text,
                                                     int frequency)
  {
    bool afterSpace = true;
    return segmentText (generator, text, frequency, afterSpace);
  }

  // Characters of text that have a Morse form, and so will be sent. The
  // "of m" in the Characters: n/m label, for text still in the Tx box.
  inline int sendableCount (QString const& text)
  {
    int count = 0;
    bool lastWasSpace = true;   // as segmentText counts them
    for (auto const c : text)
      {
        bool const space = c == QLatin1Char (' ');
        if (space && lastWasSpace) continue;
        if (!sendable (c)) continue;
        lastWasSpace = space;
        ++count;
      }
    return count;
  }

  // The RF a transmission goes out on. With the Rx VFO in CW its dial reads
  // the carrier and the Tx dial sits a tone below it, so the carrier lands on
  // the Rx dial; otherwise the tone rides on the dial as in the other modes.
  inline quint64 transmittedFrequency (quint64 rxDial, int toneHz, bool rxVfoInCw)
  {
    return rxVfoInCw ? rxDial : rxDial + toneHz;
  }

  // An RST report, with N for a cut 9: 559, 55N, 5NN, 339. T is 9 or N,
  // which also keeps band names such as 144, 222 and 432 out.
  inline bool isRstReport (QString const& word)
  {
    static QRegularExpression const rst {QStringLiteral ("^[1-5][1-9N][9N]$")};
    return rst.match (word).hasMatch ();
  }

  // The report text sends, for the log: the one in the Rpt: box if it goes
  // out as a word of its own, else the last RST-shaped word, else none.
  // Macros are expanded as they go into the Tx box, so a %R arrives here as
  // the report itself.
  inline QString reportSent (QString const& text, QString const& configured)
  {
    auto const words = text.toUpper ().split (QLatin1Char (' '), Qt::SkipEmptyParts);
    auto const report = configured.toUpper ();
    if (!report.isEmpty () && words.contains (report)) return report;
    for (auto i = words.size () - 1; i >= 0; --i)
      if (isRstReport (words.at (i))) return words.at (i);
    return {};
  }

  // Whether text has anything to key. Text without one would be retried at
  // every refill and hold PTT up with nothing sent.
  inline bool hasSendable (QString const& text)
  {
    for (auto const c : text)
      if (c != QLatin1Char (' ') && sendable (c)) return true;
    return false;
  }

  // Characters of a committed request already heard. One segment is one
  // character and a character is atomic, so it counts only once fully sent --
  // which is also why the Tx box never shows a half-sent character.
  inline int sentCharacters (Jtty::TransmitQueue::Request const& request,
                             qint64 servedSamples)
  {
    int sent = 0;
    for (auto const& segment : request.segments)
      {
        if (!segment.endSample || servedSamples < segment.endSample) continue;
        if (Jtty::isJttyFillerText (segment.text)) continue;
        sent += segment.text.size ();
      }
    return sent;
  }

  // Key-down with nothing typed yet. JTTY sends diddle; CW goes quiet, so the
  // only thing holding the transmitter up is that the audio keeps flowing.
  // It carries JTTY's filler text so everything that already hides filler from
  // the display, the log and the echo keeps hiding it.
  inline Jtty::TransmitSegment fillerSegment (Generator& generator,
                                              int frequency)
  {
    Jtty::TransmitSegment segment;
    segment.text = Jtty::jttyFillerText;
    generator.appendSilence (fillerUnits, segment.pcm);
    segment.samples = segment.pcm.size ();
    segment.frequency = frequency;
    return segment;
  }
}

#endif
