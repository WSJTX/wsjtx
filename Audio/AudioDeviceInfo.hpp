#ifndef AUDIO_DEVICE_INFO_HPP__
#define AUDIO_DEVICE_INFO_HPP__

#include <QtGlobal>

#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
#include <QAudioDevice>
using AudioDeviceInfo = QAudioDevice;
#else
#include <QAudioDeviceInfo>
using AudioDeviceInfo = QAudioDeviceInfo;
QString qt5_output_name_for_id (QByteArray const&);
#endif

#endif
