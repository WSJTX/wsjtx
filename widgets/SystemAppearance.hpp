#ifndef WSJTX_SYSTEM_APPEARANCE_HPP
#define WSJTX_SYSTEM_APPEARANCE_HPP

#include <QObject>

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#endif
#ifdef Q_OS_MACOS
#include <memory>
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
#include <QDBusVariant>
#endif

class QApplication;
#ifdef Q_OS_MACOS
class MacAppearanceObserver;
#endif

class SystemAppearance final : public QObject
#ifdef Q_OS_WIN
  , private QAbstractNativeEventFilter
#endif
{
  Q_OBJECT
public:
  enum class Scheme {Unknown, Light, Dark};

  explicit SystemAppearance (QApplication&);
  ~SystemAppearance () override;

  Scheme scheme () const;
  bool highContrast () const;
  bool pending () const;
  void start ();
  void refresh ();
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  void setIgnoreQtColorSchemeChanges (bool ignore) {ignore_qt_color_scheme_changes_ = ignore;}
#endif

Q_SIGNALS:
  void changed ();

private:
#ifdef Q_OS_WIN
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
  bool nativeEventFilter (QByteArray const&, void *, long *) override;
#else
  bool nativeEventFilter (QByteArray const&, void *, qintptr *) override;
#endif
#endif
#ifdef Q_OS_MACOS
  std::unique_ptr<MacAppearanceObserver> mac_observer_;
#endif
#ifdef WSJTX_HAVE_APPEARANCE_DBUS
  void readPortal ();
  Q_SLOT void portalSettingChanged (QString const&, QString const&, QDBusVariant const&);

  Scheme portal_scheme_ {Scheme::Unknown};
  bool portal_contrast_ {};
  bool portal_pending_ {};
  quint64 portal_read_generation_ {};
  quint64 scheme_generation_ {};
  quint64 contrast_generation_ {};
#endif

  [[maybe_unused]] QApplication& app_;
  bool started_ {};
  bool refresh_pending_ {};
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  bool ignore_qt_color_scheme_changes_ {};
#endif
};

#endif
