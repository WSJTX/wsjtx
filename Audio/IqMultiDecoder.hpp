// -*- Mode: C++ -*-
#ifndef IQ_MULTI_DECODER_HPP__
#define IQ_MULTI_DECODER_HPP__

#include <memory>
#include <vector>

#include <QDir>
#include <QList>
#include <QObject>
#include <QString>

#include "Audio/IqDecodeMerge.hpp"
#include "Audio/IqMultiChannelRx.hpp"

class QProcess;

// Runs one jt9 per channel on the audio periods of an IqMultiChannelRx (FT8,
// JT65 and Q65), merges what the overlapping channels decode twice, and
// reports the result with the frequencies the channels were given.
//
// jt9 runs in file mode on a wav per channel, so each channel is an independent
// process and there is no shared decoder state. At most maxParallel run at once;
// a period that arrives while the previous one is still decoding replaces any
// period already waiting.
class IqMultiDecoder : public QObject
{
  Q_OBJECT

public:
  struct Params
  {
    QString jt9_path;
    QString mode {"JT65"};          // JT65, Q65 or FT8
    QChar submode {'B'};            // A..E
    int depth {3};                  // fixed (JT65: with the deep search, bit 32); the operator's decode depth and Ftol do not apply
    int ftol {3000};
    bool vhf {false};               // the main decoder's VHF features (jt9 -X 64), JT65 and Q65 only (JT65 always)
    QString call3_path;             // the user's CALL3.TXT, for the JT65 deep search (empty: none)
    QString share_dir;              // the decoder's shipped data (ALLCALL7.TXT for FT8, cty.dat), as -r
    QString my_call;                // the operator's call, as -c, JT65 only (empty: jt9 assumes K1ABC)
    int maxParallel {4};
    double period_s {60.0};
  };

  struct Decode
  {
    double offset_hz {0.0};         // signal frequency, from the same reference as the channels
    double dt {0.0};
    int snr {0};
    QString message;
    QString utc;                    // HHMM or HHMMSS of the period
    int channel {0};
    QString mode;                   // the mode it was decoded as
  };

  explicit IqMultiDecoder (QObject * parent = nullptr);
  ~IqMultiDecoder () override;

  void setParams (Params const& p) {params_ = p;}

  // offsets: the channels' audio-0 frequencies (as given to IqMultiChannelRx). The
  // job keeps the parameters in force now.
  void decode (IqMultiChannelRx::Period period, std::vector<double> offsets);

  // Ends the period being decoded and drops the one waiting; nothing is reported for them.
  void cancel ();

  // False when the message looks like noise decoded by luck (see IqDecodeText.cpp).
  static bool plausible (QString const& message);

  // Parses one jt9 output line (time snr dt freq sep message); false when it is not a decode.
  // jt65: the line is in JT65's fixed layout (22 character message, then the VHF flags, which are
  // returned in flags and are not part of the message).
  static bool parseLine (QString const& line, int * snr, double * dt, int * audio_hz, QString * message,
                         QString * utc, bool jt65 = false, QString * flags = nullptr);

  // True for JT65 flags (as parseLine returns them) of a decode that is a guess: a-priori, or a
  // deep search of low quality.
  static bool jt65FlagsMarkNoise (QString const& flags);

Q_SIGNALS:
  void decoded (QList<IqMultiDecoder::Decode> decodes, qint64 period_start_utc_s);

  // A period was replaced by a newer one before it was decoded: the decoder is behind.
  void periodSkipped ();

  // In a period some decoders could not start, crashed, were ended for taking too long or
  // reported an error; their output is not used. Not given for a cancelled period.
  void decodersFailed (int failed, int total);

private:
  struct Job;
  void start_next ();
  void channel_done (int k);

  Params params_;
  QDir dir_;
  std::unique_ptr<Job> job_;
  std::unique_ptr<Job> waiting_;
  quint64 serial_ {0};
};

Q_DECLARE_METATYPE (IqMultiDecoder::Decode)

#endif
