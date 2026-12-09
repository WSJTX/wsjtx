#include "Audio/AudioStreamDescriptor.hpp"

#include <QAudioFormat>

AudioStreamDescriptor audioStreamDescriptorFromQAudioFormat (
  QAudioFormat const& format)
{
  AudioStreamDescriptor descriptor;
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  if (!format.isValid ()) return descriptor;

  descriptor.sample_rate_hz = format.sampleRate ();
  descriptor.sample_size_bits = format.bytesPerSample () * 8;
  descriptor.channel_count = format.channelCount ();
  switch (format.sampleFormat ())
    {
    case QAudioFormat::UInt8:
      descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::UnsignedInteger;
      break;
    case QAudioFormat::Int16:
    case QAudioFormat::Int32:
      descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
      break;
    case QAudioFormat::Float:
      descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::FloatingPoint;
      break;
    case QAudioFormat::Unknown:
      break;
    default:
      return {};
    }
  if (descriptor.sample_size_bits > 8)
    {
      descriptor.byte_order = Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        ? AudioStreamDescriptor::ByteOrder::LittleEndian
        : AudioStreamDescriptor::ByteOrder::BigEndian;
    }
#else
  if (!format.isValid () || format.codec () != "audio/pcm"
      || format.sampleSize () <= 0 || format.sampleSize () % 8)
    {
      return descriptor;
    }

  descriptor.sample_rate_hz = format.sampleRate ();
  descriptor.sample_size_bits = format.sampleSize ();
  descriptor.channel_count = format.channelCount ();

  switch (format.sampleType ())
    {
    case QAudioFormat::SignedInt:
      descriptor.sample_encoding =
        AudioStreamDescriptor::SampleEncoding::SignedInteger;
      break;

    case QAudioFormat::UnSignedInt:
      descriptor.sample_encoding =
        AudioStreamDescriptor::SampleEncoding::UnsignedInteger;
      break;

    case QAudioFormat::Float:
      descriptor.sample_encoding =
        AudioStreamDescriptor::SampleEncoding::FloatingPoint;
      break;

    case QAudioFormat::Unknown:
      break;
    }

  if (format.sampleSize () > 8)
    {
      switch (format.byteOrder ())
        {
        case QAudioFormat::LittleEndian:
          descriptor.byte_order = AudioStreamDescriptor::ByteOrder::LittleEndian;
          break;

        case QAudioFormat::BigEndian:
          descriptor.byte_order = AudioStreamDescriptor::ByteOrder::BigEndian;
          break;
        }
    }
#endif

  if (1 == descriptor.channel_count)
    {
      descriptor.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
    }
  else if (2 == descriptor.channel_count)
    {
      descriptor.channel_layout = AudioStreamDescriptor::ChannelLayout::Stereo;
    }

  return descriptor.isValid () ? descriptor : AudioStreamDescriptor {};
}
