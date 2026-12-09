// -*- Mode: C++ -*-
#ifndef CW_TRANSMIT_HPP_
#define CW_TRANSMIT_HPP_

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
  // every speed. 13.1 units is the average character over the sendable table,
  // including the gap that follows it.
  inline constexpr double averageCharacterUnits = 13.0;
  inline constexpr double commitUnits = 2.0 * averageCharacterUnits;
  inline constexpr double fillerUnits = averageCharacterUnits;

  // One segment per character: the shortest unit the operator can hear
  // starting, so it is also the shortest that can be painted or stopped at.
  // Characters with no Morse form are dropped, as Generator::appendCharacter
  // drops them, and the text records only what was actually sent.
  inline QVector<Jtty::TransmitSegment> segmentText (Generator& generator,
                                                     QString const& text,
                                                     int frequency)
  {
    QVector<Jtty::TransmitSegment> segments;
    segments.reserve (text.size ());
    for (auto const c : text)
      {
        Jtty::TransmitSegment segment;
        if (!generator.appendCharacter (c, segment.pcm)) continue;
        if (segment.pcm.isEmpty ()) continue;
        segment.text = QString {c};
        segment.samples = segment.pcm.size ();
        segment.frequency = frequency;
        segments.append (std::move (segment));
      }
    return segments;
  }

  // Characters of text that have a Morse form, and so will be sent. The
  // "of m" in the Characters: n/m label, for text still in the Tx box.
  inline int sendableCount (QString const& text)
  {
    int count = 0;
    for (auto const c : text) if (sendable (c)) ++count;
    return count;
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

  // Where stopping cuts the audio without cutting a character: inside the
  // trailing gap of the character now sounding, which is silence, so nothing
  // clicks. 0 when nothing is sounding or what is sounding is filler -- both
  // mean there is no character to finish, so stop now.
  inline qint64 abortPoint (QVector<Jtty::TransmitQueue::Request> const& requests,
                            qint64 servedSamples, qint64 halfGapSamples)
  {
    for (auto const& request : requests)
      for (auto const& segment : request.segments)
        {
          if (!segment.endSample || segment.endSample <= servedSamples
              || segment.endSample - segment.sampleCount () > servedSamples)
            continue;
          if (Jtty::isJttyFillerText (segment.text)) return 0;
          return segment.endSample - halfGapSamples;
        }
    return 0;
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
