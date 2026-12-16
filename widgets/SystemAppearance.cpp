#include "SystemAppearance.hpp"

#include "moc_SystemAppearance.cpp"

#include <QApplication>
#include <QStyleHints>
#include <QTimer>

#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#include <cwchar>
#endif
#ifdef Q_OS_MACOS
#include "Darwin/NativeAppearance.hpp"
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QVariantMap>

using PortalSettings = QMap<QString, QVariantMap>;
Q_DECLARE_METATYPE (PortalSettings)
#endif

namespace
{
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  auto const portal_service = QStringLiteral ("org.freedesktop.portal.Desktop");
  auto const portal_path = QStringLiteral ("/org/freedesktop/portal/desktop");
  auto const portal_interface = QStringLiteral ("org.freedesktop.portal.Settings");
  auto const appearance_namespace = QStringLiteral ("org.freedesktop.appearance");
  auto const scheme_key = QStringLiteral ("color-scheme");
  auto const contrast_key = QStringLiteral ("contrast");

  uint portal_value (QVariant const& value)
  {
    return value.userType () == QMetaType::UInt ? value.toUInt () : 0;
  }

  SystemAppearance::Scheme portal_scheme (QVariant const& value)
  {
    switch (portal_value (value))
      {
      case 1: return SystemAppearance::Scheme::Dark;
      case 2: return SystemAppearance::Scheme::Light;
      default: return SystemAppearance::Scheme::Unknown;
      }
  }
#endif
}

SystemAppearance::SystemAppearance (QApplication& app)
  : app_ {app}
{
}

SystemAppearance::~SystemAppearance ()
{
#ifdef Q_OS_WIN
  if (started_ && app_.platformName () == QStringLiteral ("windows")) app_.removeNativeEventFilter (this);
#endif
}

SystemAppearance::Scheme SystemAppearance::scheme () const
{
#if QT_VERSION >= QT_VERSION_CHECK (6, 5, 0)
  auto const qt_scheme = app_.styleHints ()->colorScheme ();
  if (qt_scheme == Qt::ColorScheme::Light) return Scheme::Light;
  if (qt_scheme == Qt::ColorScheme::Dark) return Scheme::Dark;
#endif
#ifdef Q_OS_WIN
  if (app_.platformName () == QStringLiteral ("windows"))
    {
      DWORD setting {};
      DWORD size = sizeof setting;
      auto const status = RegGetValueW (
        HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &setting, &size);
      if (status == ERROR_SUCCESS && setting <= 1) return setting ? Scheme::Light : Scheme::Dark;
    }
#endif
#ifdef Q_OS_MACOS
  if (app_.platformName () == QStringLiteral ("cocoa"))
    {
      if (auto const dark = macApplicationDarkAppearance ())
        return *dark ? Scheme::Dark : Scheme::Light;
    }
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  return portal_scheme_;
#else
  return Scheme::Unknown;
#endif
}

bool SystemAppearance::highContrast () const
{
#ifdef Q_OS_WIN
  if (app_.platformName () == QStringLiteral ("windows"))
    {
      HIGHCONTRASTW contrast {};
      contrast.cbSize = sizeof contrast;
      return SystemParametersInfoW (SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0)
        && (contrast.dwFlags & HCF_HIGHCONTRASTON);
    }
#endif
#ifdef Q_OS_MACOS
  if (app_.platformName () == QStringLiteral ("cocoa")) return macApplicationIncreasedContrast ();
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  return portal_contrast_;
#else
  return false;
#endif
}

bool SystemAppearance::pending () const
{
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  return portal_pending_;
#else
  return false;
#endif
}

void SystemAppearance::start ()
{
  if (started_) return;
  started_ = true;
#if QT_VERSION >= QT_VERSION_CHECK (6, 5, 0)
  connect (app_.styleHints (), &QStyleHints::colorSchemeChanged, this, [this] {
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
    if (ignore_qt_color_scheme_changes_) return;
#endif
    refresh ();
  });
#endif
#ifdef Q_OS_WIN
  if (app_.platformName () == QStringLiteral ("windows")) app_.installNativeEventFilter (this);
#endif
#ifdef Q_OS_MACOS
  if (app_.platformName () == QStringLiteral ("cocoa"))
    mac_observer_ = std::make_unique<MacAppearanceObserver> ([this] {refresh ();});
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  auto bus = QDBusConnection::sessionBus ();
  if (bus.isConnected ())
    {
      qDBusRegisterMetaType<PortalSettings> ();
      bus.connect (portal_service, portal_path, portal_interface, QStringLiteral ("SettingChanged"),
                   this, SLOT (portalSettingChanged(QString,QString,QDBusVariant)));
      auto * watcher = new QDBusServiceWatcher {
        portal_service, bus, QDBusServiceWatcher::WatchForOwnerChange, this};
      connect (watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
               [this] (QString const&, QString const&, QString const& owner) {
                 ++portal_read_generation_;
                 portal_scheme_ = Scheme::Unknown;
                 portal_contrast_ = false;
                 portal_pending_ = false;
                 if (!owner.isEmpty ()) readPortal ();
                 refresh ();
               });
      readPortal ();
    }
#endif
}

void SystemAppearance::refresh ()
{
  if (refresh_pending_) return;
  refresh_pending_ = true;
  QTimer::singleShot (0, this, [this] {
    refresh_pending_ = false;
    Q_EMIT changed ();
  });
}

#ifdef Q_OS_WIN
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
bool SystemAppearance::nativeEventFilter (QByteArray const& type, void * message, long *)
#else
bool SystemAppearance::nativeEventFilter (QByteArray const& type, void * message, qintptr *)
#endif
{
  if (type != "windows_generic_MSG" && type != "windows_dispatcher_MSG") return false;
  auto const& event = *static_cast<MSG const *> (message);
  switch (event.message)
    {
    case WM_SETTINGCHANGE:
      if (event.wParam == SPI_SETHIGHCONTRAST
          || (event.lParam && 0 == std::wcscmp (reinterpret_cast<wchar_t const *> (event.lParam), L"ImmersiveColorSet")))
        refresh ();
      break;
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
      refresh ();
      break;
    }
  return false;
}
#endif

#ifdef WSJTX_HAVE_APPEARANCE_DBUS
void SystemAppearance::readPortal ()
{
  auto bus = QDBusConnection::sessionBus ();
  if (!bus.isConnected ()) return;

  portal_pending_ = true;
  auto const generation = ++portal_read_generation_;
  auto const scheme_generation = scheme_generation_;
  auto const contrast_generation = contrast_generation_;
  auto message = QDBusMessage::createMethodCall (
    portal_service, portal_path, portal_interface, QStringLiteral ("ReadAll"));
  message << QStringList {appearance_namespace};
  auto * watcher = new QDBusPendingCallWatcher {bus.asyncCall (message, 1500), this};
  connect (watcher, &QDBusPendingCallWatcher::finished, this,
           [this, generation, scheme_generation, contrast_generation] (QDBusPendingCallWatcher * reply) {
             QDBusPendingReply<PortalSettings> const result {*reply};
             reply->deleteLater ();
             if (generation != portal_read_generation_) return;

             portal_pending_ = false;
             if (result.isValid ())
               {
                 auto const values = result.value ().value (appearance_namespace);
                 // Each key may have changed independently while awaiting the initial snapshot.
                 if (scheme_generation == scheme_generation_)
                   portal_scheme_ = portal_scheme (values.value (scheme_key));
                 if (contrast_generation == contrast_generation_)
                   portal_contrast_ = portal_value (values.value (contrast_key)) == 1;
               }
             refresh ();
           });
}

void SystemAppearance::portalSettingChanged (QString const& group, QString const& key, QDBusVariant const& value)
{
  if (group != appearance_namespace) return;
  if (key == scheme_key)
    {
      ++scheme_generation_;
      auto const scheme = portal_scheme (value.variant ());
      if (scheme == portal_scheme_) return;
      portal_scheme_ = scheme;
    }
  else if (key == contrast_key)
    {
      ++contrast_generation_;
      auto const contrast = portal_value (value.variant ()) == 1;
      if (contrast == portal_contrast_) return;
      portal_contrast_ = contrast;
    }
  else return;
  refresh ();
}
#endif
