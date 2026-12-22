#ifndef AUDIO_OUTPUT_FORMAT_HPP__
#define AUDIO_OUTPUT_FORMAT_HPP__

#include "Audio/AudioDeviceInfo.hpp"

#include <QAudioFormat>
#include <QList>
#include <QSysInfo>

namespace AudioOutputFormat
{
  constexpr unsigned default_sample_rate_hz {48000};

  inline QAudioFormat makeFormatFromPreferred (QAudioFormat format, int channels,
                                               unsigned sample_rate_hz = default_sample_rate_hz)
  {
    format.setChannelCount (channels);
    format.setSampleRate (int (sample_rate_hz));
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    format.setSampleFormat (QAudioFormat::Int16);
#else
    format.setCodec ("audio/pcm");
    format.setSampleType (QAudioFormat::SignedInt);
    format.setSampleSize (16);
    format.setByteOrder (QAudioFormat::Endian (QSysInfo::ByteOrder));
#endif
    return format;
  }

  inline QAudioFormat makeFormat (AudioDeviceInfo const& device, int channels,
                                  unsigned sample_rate_hz = default_sample_rate_hz)
  {
    return makeFormatFromPreferred (device.preferredFormat (), channels, sample_rate_hz);
  }

  inline QList<int> supportedChannelCounts (AudioDeviceInfo const& device,
                                            unsigned sample_rate_hz = default_sample_rate_hz)
  {
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    // On Qt 6, a timed-out or failed WASAPI probe returns 0 here without exposing an error.
    // Return empty (unknown) immediately so one slow probe cannot split across channel checks.
    if (device.maximumChannelCount () <= 0)
      {
        return {};
      }
#endif
    auto const preferred = device.preferredFormat ();
    QList<int> channels;
    for (int count : {1, 2})
      {
        auto const format = makeFormatFromPreferred (preferred, count, sample_rate_hz);
        if (format.isValid () && device.isFormatSupported (format))
          {
            channels.append (count);
          }
      }
    return channels;
  }
}

#endif
