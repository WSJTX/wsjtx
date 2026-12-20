#include "AudioDeviceInfo.hpp"

#if defined (Q_OS_MACOS)
#include <CoreAudio/CoreAudio.h>
#elif defined (Q_OS_WIN)
#include <QScopeGuard>
#include <qt_windows.h>
#include <mmdeviceapi.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#endif

// A Qt 6 description can belong to a different interface after a disconnect.
// Verify the saved endpoint before looking for a unique Qt 5 output name.
QString qt5_output_name_for_id (QByteArray const& id)
{
  auto const uid = QString::fromUtf8 (id);
  if (uid.isEmpty () || uid.contains (QChar::Null) || uid.toUtf8 () != id) return {};
#if defined (Q_OS_MACOS)
  AudioObjectPropertyAddress address {kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal, 0};
  AudioDeviceID device = kAudioObjectUnknown;
  UInt32 size = sizeof device;
  auto const key = uid.toCFString ();
  auto const status = AudioObjectGetPropertyData (kAudioObjectSystemObject, &address, sizeof key, &key, &size, &device);
  CFRelease (key);
  if (status != noErr || device == kAudioObjectUnknown) return {};

  address = {kAudioDevicePropertyStreams, kAudioDevicePropertyScopeOutput, 0};
  if (AudioObjectGetPropertyDataSize (device, &address, 0, nullptr, &size) != noErr || !size) return {};
  address.mSelector = kAudioObjectPropertyName;
  CFStringRef name = nullptr;
  size = sizeof name;
  if (AudioObjectGetPropertyData (device, &address, 0, nullptr, &size, &name) != noErr || !name) return {};
  auto const result = QString::fromCFString (name);
  CFRelease (name);
  return result;
#elif defined (Q_OS_WIN)
  auto const hr = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED (hr) && hr != RPC_E_CHANGED_MODE) return {};
  auto uninitialize = qScopeGuard ([hr] { if (SUCCEEDED (hr)) CoUninitialize (); });
  IMMDeviceEnumerator * enumerator = nullptr;
  if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS (&enumerator)))) return {};
  auto release_enumerator = qScopeGuard ([enumerator] { enumerator->Release (); });
  IMMDevice * device = nullptr;
  if (FAILED (enumerator->GetDevice (uid.toStdWString ().c_str (), &device))) return {};
  auto release_device = qScopeGuard ([device] { device->Release (); });
  DWORD state = 0;
  if (FAILED (device->GetState (&state)) || state != DEVICE_STATE_ACTIVE) return {};
  IMMEndpoint * endpoint = nullptr;
  if (FAILED (device->QueryInterface (IID_PPV_ARGS (&endpoint)))) return {};
  auto release_endpoint = qScopeGuard ([endpoint] { endpoint->Release (); });
  EDataFlow flow;
  if (FAILED (endpoint->GetDataFlow (&flow)) || flow != eRender) return {};
  IPropertyStore * properties = nullptr;
  if (FAILED (device->OpenPropertyStore (STGM_READ, &properties))) return {};
  auto release_properties = qScopeGuard ([properties] { properties->Release (); });
  PROPVARIANT name {};
  auto clear_name = qScopeGuard ([&name] { PropVariantClear (&name); });
  if (FAILED (properties->GetValue (PKEY_Device_FriendlyName, &name)) || name.vt != VT_LPWSTR) return {};
  return QString::fromWCharArray (name.pwszVal);
#elif defined (Q_OS_LINUX)
  return uid;
#else
  return {};
#endif
}
