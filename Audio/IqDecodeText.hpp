#ifndef IQ_DECODE_TEXT_HPP__
#define IQ_DECODE_TEXT_HPP__

#include <vector>

#include <QDateTime>
#include <QDir>
#include <QString>
#include <QStringList>

// What the Wide decode and the secondary-mode decoders share: reading jt9 output
// lines, judging whether a decode is noise, and writing the 12 kHz wav that jt9
// and wsprd read.
namespace IqDecodeText
{
  // Parses one jt9 output line (time snr dt freq sep message); false when it is not a decode.
  // jt65: the line is in JT65's fixed layout (22 character message, then the VHF flags, which are
  // returned in flags and are not part of the message).
  bool parseLine (QString const& line, int * snr, double * dt, int * audio_hz, QString * message,
                  QString * utc, bool jt65 = false, QString * flags = nullptr);

  // True for JT65 flags (as parseLine returns them) of a decode that is a guess: a-priori, or a
  // deep search of low quality.
  bool jt65FlagsMarkNoise (QString const& flags);

  // False when the message looks like noise decoded by luck. A decoder started afresh for each
  // period cannot resolve a hashed call heard in an earlier one and prints it as "<...>";
  // with allow_unresolved_hash a message with one "<...>" is kept when at least two other words
  // remain and one of them is a callsign.
  bool plausible (QString const& message, bool allow_unresolved_hash = false);

  // A Wide decode line for Band Activity, in the columns of a main decode: the same time, dB and DT
  // columns, and the message starting where the main decoder's messages start. The offset from the dial
  // can be negative and has seven characters (-100000).
  QString wideLine (QString const& utc, int snr, double dt, double offset_hz, QString const& message);

  // A Wide decode's time (HHMM from periods of 60 s) as the main decoder prints it: Q65 always has
  // seconds, so "00" is added for it. The other modes keep theirs.
  QString mainTime (QString const& utc, QString const& mode);

  // Removes the directories of root whose names match one of name_filters and that were last
  // changed more than max_age_s before now; returns how many. The decoders' working directories carry
  // the process id, so a later run does not remove one that an earlier run left behind.
  int removeStaleDirs (QDir const& root, QStringList const& name_filters, qint64 max_age_s, QDateTime const& now);

  // Mono 16 bit 12000 Hz wav.
  void writeWav12k (QString const& path, std::vector<short> const& samples);
}

#endif
