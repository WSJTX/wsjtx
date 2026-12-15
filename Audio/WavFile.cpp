#include "WavFile.hpp"
#include <algorithm>
#include <limits>
#include <QAudioFormat>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTimeZone>
#include "Audio/BWFFile.hpp"
#include "revision_utils.hpp"

namespace
{
bool is_supported_decode_format (BWFFile::PcmFormat const& format)
{
  if (!format.isValid () || 1 != format.channel_count)
    {
      return false;
    }

  if (11025 == format.sample_rate && 8 == format.bits_per_sample)
    {
      return true;
    }

  return (11025 == format.sample_rate || 12000 == format.sample_rate)
    && 16 == format.bits_per_sample
    && QSysInfo::ByteOrder == format.byte_order;
}
}

namespace Radio
{

WavFile::LoadResult WavFile::load (QString const& name, int max_frames)
{
  LoadResult result;
  if (max_frames <= 0)
    {
      result.error = name + ": invalid WAV frame limit";
      return result;
    }

  BWFFile file {QAudioFormat {}, name};
  if (!file.open (BWFFile::ReadOnly))
    {
      result.error = name + ": " + file.errorString ();
      return result;
    }

  auto const& pcm = file.pcmFormat ();
  auto const bytes_per_frame = pcm.bytesPerFrame ();
  if (!is_supported_decode_format (pcm) || bytes_per_frame <= 0)
    {
      result.error = name + ": unsupported WAV format";
      return result;
    }
  result.format = file.format ();

  auto const origination = file.bext_origination_date_time ();
  auto const reference = file.bext_time_reference ();
  auto const rate = result.format.sampleRate ();
  if (origination.isValid () && reference < quint64 (rate) * 86400) {
    result.firstSampleUtc = QDateTime {origination.date (), QTime {0, 0},
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
      QTimeZone {QTimeZone::UTC}}
#else
      Qt::UTC}
#endif
      .addMSecs (qint64 (reference * 1000 / quint64 (rate)));
    result.samplesSinceMidnight = reference;
    result.timeReferenceRate = rate;
  }

  auto max_bytes = std::min<qint64> (
      static_cast<qint64> (max_frames) * bytes_per_frame,
      (std::numeric_limits<int>::max) ());
  max_bytes -= max_bytes % bytes_per_frame;
  auto bytes_to_read = std::min (max_bytes, file.size ());
  bytes_to_read -= bytes_to_read % bytes_per_frame;

  result.samples.resize (static_cast<int> (bytes_to_read));
  qint64 bytes_read {0};
  if (bytes_to_read > 0)
    {
      bytes_read = file.read (result.samples.data (), bytes_to_read);
      if (bytes_read < 0)
        {
          result.samples.clear ();
          result.error = name + ": " + file.errorString ();
          return result;
        }
    }

  bytes_read -= bytes_read % bytes_per_frame;
  result.samples.resize (static_cast<int> (bytes_read));
  result.frames = static_cast<int> (bytes_read / bytes_per_frame);
  return result;
}

QString WavFile::save (QString const& name, short const * data, int samples,
                       QString const& my_callsign, QString const& my_grid,
                       QString const& mode, qint32 sub_mode,
                       Frequency frequency, QString const& his_call,
                       QString const& his_grid, QString const& dgrd)
{
  BWFFile::PcmFormat const format {12000, 1, 16, QSysInfo::ByteOrder};
  auto source = QString {"%1; %2"}.arg (my_callsign).arg (my_grid);
  auto comment = QString {"Mode=%1%2; Freq=%3%4"}
                   .arg (mode)
                   .arg (QString {(mode.contains ('J') && !mode.contains ('+'))
                         || mode.startsWith ("FST4") || mode.startsWith ('Q')
                         ? QString {"; Sub Mode="} + QString::number (int (samples / 12000)) + QChar {'A' + sub_mode}
                       : QString {}})
                   .arg (Radio::frequency_MHz_string (frequency))
                   .arg (QString {mode!="WSPR" ? QString {"; DXCall=%1; DXGrid=%2"}
         .arg (his_call)
         .arg (his_grid).toLocal8Bit () : ""});
  BWFFile::InfoDictionary list_info {
      {{{'I','S','R','C'}}, source.toLocal8Bit ()},
      {{{'I','S','F','T'}}, program_title (revision ()).simplified ().toLocal8Bit ()},
      {{{'I','C','R','D'}}, QDateTime::currentDateTimeUtc ()
                          .toString ("yyyy-MM-ddTHH:mm:ss.zzzZ").toLocal8Bit ()},
      {{{'I','C','M','T'}}, comment.toLocal8Bit ()},
      {{{'D','G','R','D'}}, dgrd.toLocal8Bit()},  //added for Bob KA1GT
        };
  BWFFile wav {format, name + ".wav", list_info};
  return writeRecording (wav, data, samples, QIODevice::WriteOnly);
}

QString WavFile::writeRecording (BWFFile& wav, short const * data, qint64 samples,
                                 QIODevice::OpenMode mode)
{
  auto const path = wav.fileName ();
  if (!QDir {}.mkpath (QFileInfo {path}.absolutePath ())) {
    return path + ": " + BWFFile::tr ("Cannot create the recording directory");
  }
  if (!wav.open (mode)) return path + ": " + wav.errorString ();

  qint64 const bytes = samples * sizeof (short);
  bool const written = wav.write (reinterpret_cast<char const *> (data), bytes) == bytes;
  QString const writeError = written ? QString {} : wav.errorString ();
  bool const finalized = wav.finalize ();
  if (written && finalized) return {};

  QFile::remove (path);
  return path + ": " + (written ? wav.errorString () : writeError);
}

void WavFile::killWaveFile (QString const& name, bool saveAll, bool saveDecoded,
                            bool bDecoded, QString const& mode)
{
  if (name.size () && !(saveAll || (saveDecoded && bDecoded))) {
    QFile f1 {name + ".wav"};
    if (f1.exists ()) f1.remove ();
    if (mode == "WSPR" || mode == "FST4W") {
      QFile f2 {name + ".c2"};
      if (f2.exists ()) f2.remove ();
    }
  }
}

}
