#ifndef WAVFILE_HPP
#define WAVFILE_HPP

#include <QAudioFormat>
#include <QByteArray>
#include <QDateTime>
#include <QIODevice>
#include <QString>
#include "Radio.hpp"

class BWFFile;

namespace Radio
{

class WavFile
{
public:
  struct LoadResult
  {
    QByteArray samples;
    QAudioFormat format;
    QString error;
    QDateTime firstSampleUtc;
    quint64 samplesSinceMidnight {0};
    int timeReferenceRate {0};
    int frames {0};

    bool isValid () const {return error.isEmpty ();}
  };

  static LoadResult load (QString const& name, int max_frames);
  static QString save (QString const& name, short const * data, int samples,
                       QString const& my_callsign, QString const& my_grid,
                       QString const& mode, qint32 sub_mode,
                       Frequency frequency, QString const& his_call,
                       QString const& his_grid, QString const& dgrd);
  static QString writeRecording (BWFFile& wav, short const * data, qint64 samples,
                                 QIODevice::OpenMode mode);
  static void killWaveFile (QString const& name, bool saveAll, bool saveDecoded,
                            bool bDecoded, QString const& mode);
};

}

#endif // WAVFILE_HPP
