// SPDX-License-Identifier: GPL-3.0-or-later
#include "ServiceBrowserAvahi.hpp"

#include <arpa/inet.h>

#include <tuple>

#include <QDBusArgument>
#include <QDBusError>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QPointer>
#include <QVariant>

namespace
{
  QString serverInterface () {return QStringLiteral ("org.freedesktop.Avahi.Server");}
  QString browserInterface () {return QStringLiteral ("org.freedesktop.Avahi.ServiceBrowser");}
  QString resolverInterface () {return QStringLiteral ("org.freedesktop.Avahi.ServiceResolver");}

  // Avahi's numbers
  constexpr int anyInterface {-1};
  constexpr int anyProtocol {-1};       // AVAHI_PROTO_UNSPEC
  constexpr int ipv4 {0};               // AVAHI_PROTO_INET
  constexpr quint32 noAddress {8};      // AVAHI_LOOKUP_NO_ADDRESS
  constexpr int maximumHeld {1024};

  // A daemon that is not running is not started from here.
  QDBusMessage methodCall (QString const& service, QString const& path, QString const& interface
                           , QString const& method)
  {
    auto call = QDBusMessage::createMethodCall (service, path, interface, method);
    call.setAutoStartService (false);
    return call;
  }

  // Nobody waits for the answer.
  void freeObject (QDBusConnection const& bus, QString const& service, QString const& path
                   , QString const& interface)
  {
    bus.send (methodCall (service, path, interface, QStringLiteral ("Free")));
  }

  // The text when it is an IPv4 address in dotted decimal, and nothing else.
  QByteArray ipv4Address (QString const& text)
  {
    auto const bytes = text.toUtf8 ();
    in_addr address;
    return 1 == inet_pton (AF_INET, bytes.constData (), &address) ? bytes : QByteArray {};
  }

  // The pairs in the announced order: the daemon hands the strings over last
  // first. Strings without a key are left out, as RFC 6763 section 6.4 asks.
  QList<QPair<QByteArray, QByteArray>> txtPairs (QList<QByteArray> const& strings)
  {
    QList<QPair<QByteArray, QByteArray>> pairs;
    for (auto last = strings.crbegin (); last != strings.crend (); ++last)
      {
        auto const& string = *last;
        auto const equals = string.indexOf ('=');
        if (equals < 0 && !string.isEmpty ())
          {
            pairs.append ({string, QByteArray {}});
          }
        else if (equals > 0)
          {
            // empty but not null with nothing after the '='
            pairs.append ({string.left (equals)
                           , QByteArray {string.constData () + equals + 1, string.size () - equals - 1}});
          }
      }
    return pairs;
  }
}

bool ServiceBrowserAvahi::Instance::operator < (Instance const& other) const
{
  return std::tie (interfaceIndex, protocol, name, type, domain)
    < std::tie (other.interfaceIndex, other.protocol, other.name, other.type, other.domain);
}

bool ServiceBrowserAvahi::Instance::isSameService (Instance const& other) const
{
  return interfaceIndex == other.interfaceIndex && name == other.name && type == other.type
    && domain == other.domain;
}

ServiceRecord ServiceBrowserAvahi::Instance::record () const
{
  ServiceRecord record;
  record.instance = name.toUtf8 ();
  record.type = type.toUtf8 ();
  record.domain = domain.toUtf8 ();
  if (!record.domain.endsWith ('.'))
    {
      record.domain += '.';     // Avahi says "local"
    }
  record.interfaceIndex = static_cast<quint32> (interfaceIndex);
  return record;
}

ServiceBrowserAvahi::ServiceBrowserAvahi (QObject * parent, QDBusConnection const& bus
                                          , QString const& service)
  : ServiceBrowser {parent}
  , bus_ {bus}
  , service_ {service}
{
}

ServiceBrowserAvahi::~ServiceBrowserAvahi ()
{
  stop ();
}

void ServiceBrowserAvahi::start (QString const& type)
{
  if (active_ && type == type_)
    {
      return;
    }
  stop ();

  type_ = type;
  if (!bus_.isConnected ())
    {
      Q_EMIT failed (QStringLiteral ("there is no D-Bus system bus to reach the Avahi daemon on"));
      return;
    }
  active_ = true;
  // Listening comes before asking, and for every object: the daemon may tell
  // of a new object before this browser knows where that object is.
  if (!listen (true))
    {
      fail (QStringLiteral ("the signals of the Avahi daemon cannot be listened to"));
      return;
    }
  // No parent: it has to outlive a browser that is deleted while it tells.
  watcher_ = new QDBusServiceWatcher {service_, bus_, QDBusServiceWatcher::WatchForUnregistration};
  connect (watcher_, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
      fail (QStringLiteral ("the Avahi daemon has left the D-Bus system bus"), false);
    });

  findDaemon ();
}

void ServiceBrowserAvahi::stop ()
{
  close (true);
}

// The signals are asked for from any sender. With the daemon's name, Qt would
// first wait for the bus to say who owns that name. Who sent a signal is
// looked at when it arrives.
bool ServiceBrowserAvahi::listen (bool on)
{
  struct
  {
    QString interface;
    QString name;
  } const all[] {
    {browserInterface (), QStringLiteral ("ItemNew")},
    {browserInterface (), QStringLiteral ("ItemRemove")},
    {browserInterface (), QStringLiteral ("Failure")},
    {resolverInterface (), QStringLiteral ("Found")},
    {resolverInterface (), QStringLiteral ("Failure")},
  };
  bool done {true};
  for (auto const& each : all)
    {
      if (on)
        {
          done = bus_.connect (QString {}, QString {}, each.interface, each.name
                               , this, SLOT (received (QDBusMessage))) && done;
        }
      else
        {
          bus_.disconnect (QString {}, QString {}, each.interface, each.name
                           , this, SLOT (received (QDBusMessage)));
        }
    }
  return done;
}

// Asks the bus who owns the daemon's name. Everything after that is sent to
// that owner by its own name, and only what comes from it is listened to.
void ServiceBrowserAvahi::findDaemon ()
{
  QPointer<ServiceBrowserAvahi> const self {this};
  auto const browse = browse_;
  auto call = QDBusMessage::createMethodCall (QStringLiteral ("org.freedesktop.DBus")
                                              , QStringLiteral ("/org/freedesktop/DBus")
                                              , QStringLiteral ("org.freedesktop.DBus")
                                              , QStringLiteral ("GetNameOwner"));
  call << service_;
  // No parent: a receiver of failed may delete this browser.
  auto * const watcher = new QDBusPendingCallWatcher {bus_.asyncCall (call)};
  connect (watcher, &QDBusPendingCallWatcher::finished, watcher
           , [self, browse] (QDBusPendingCallWatcher * finished) {
      finished->deleteLater ();
      QDBusPendingReply<QString> const answer {*finished};
      if (!self || !self->active_ || self->browse_ != browse)
        {
          return;
        }
      if (!answer.isError ())
        {
          self->makeBrowser (answer.value ());
        }
      else if (answer.error ().name () == QLatin1String {"org.freedesktop.DBus.Error.NameHasNoOwner"})
        {
          self->fail (QStringLiteral ("there is no Avahi daemon: nobody owns the D-Bus name %1")
                      .arg (self->service_), false);
        }
      else
        {
          self->fail (QStringLiteral ("the D-Bus system bus does not tell who owns the name %1: %2: %3")
                      .arg (self->service_, answer.error ().name (), answer.error ().message ())
                      , false);
        }
    });
}

void ServiceBrowserAvahi::makeBrowser (QString const& daemon)
{
  daemon_ = daemon;
  auto call = methodCall (daemon_, QStringLiteral ("/"), serverInterface ()
                          , QStringLiteral ("ServiceBrowserNew"));
  call << anyInterface << anyProtocol << type_ << QString {} << quint32 {0};
  ask (call, browserInterface (), [this] (Answer const& answer) {browserMade (answer);});
}

// Sends a request that makes an object at the daemon. The answer names the
// object. When this browse has ended by then, or the browser is gone, the
// object is given back at once.
void ServiceBrowserAvahi::ask (QDBusMessage const& call, QString const& interface
                               , std::function<void (Answer const&)> answered)
{
  ++asked_;
  QPointer<ServiceBrowserAvahi> const self {this};
  auto const browse = browse_;
  auto const bus = bus_;
  auto const daemon = call.service ();
  // No parent: the answer is wanted also when this browser is deleted.
  auto * const watcher = new QDBusPendingCallWatcher {bus_.asyncCall (call)};
  connect (watcher, &QDBusPendingCallWatcher::finished, watcher
           , [self, browse, bus, daemon, interface, answered] (QDBusPendingCallWatcher * finished) {
      finished->deleteLater ();
      Answer const answer {*finished};
      if (self && self->active_ && self->browse_ == browse)
        {
          --self->asked_;
          answered (answer);    // may end in a signal: nothing after it
        }
      else if (!answer.isError ())
        {
          freeObject (bus, daemon, answer.value ().path (), interface);
        }
    });
}

void ServiceBrowserAvahi::browserMade (Answer const& answer)
{
  if (answer.isError ())
    {
      fail (QStringLiteral ("the Avahi daemon (D-Bus name %1) does not browse: %2: %3")
            .arg (service_, answer.error ().name (), answer.error ().message ()));
      return;
    }
  browser_ = answer.value ().path ();
  handleHeld ();
}

void ServiceBrowserAvahi::resolverMade (Instance const& instance, quint64 serial, Answer const& answer)
{
  if (!answer.isError ())
    {
      auto const path = answer.value ().path ();
      auto const known = instances_.find (instance);
      if (known != instances_.end () && known->second.serial == serial)
        {
          known->second.path = path;
          resolvers_.insert (path, instance);
        }
      else
        {
          // the instance was withdrawn in the meantime
          freeObject (bus_, daemon_, path, resolverInterface ());
        }
    }
  // An error concerns this one instance: it stays unresolved and browsing
  // goes on.
  handleHeld ();
}

void ServiceBrowserAvahi::received (QDBusMessage const& message)
{
  if (active_)                  // one may have been on its way when the browser was stopped
    {
      handle (message);
    }
}

// Every path below ends in at most one signal of this browser, as the last
// thing done: its receiver may stop, restart or delete the browser.
void ServiceBrowserAvahi::handle (QDBusMessage const& message)
{
  if (message.service () != daemon_)
    {
      return;                   // not from the daemon that browses for this browser
    }
  auto const path = message.path ();
  auto const member = message.member ();
  auto const arguments = message.arguments ();
  auto const fromBrowser = message.interface () == browserInterface ();
  auto const resolver = resolvers_.constFind (path);
  if (fromBrowser ? path != browser_ : resolver == resolvers_.constEnd ())
    {
      // Another browser's, or of an object that the daemon has made and not
      // yet named to this one: then it is looked at again with the answer.
      if (asked_ > 0 && held_.size () < maximumHeld)
        {
          held_ << message;
        }
      return;
    }

  if (!fromBrowser)
    {
      auto const instance = resolver.value ();
      if (member == QLatin1String {"Found"})
        {
          if (message.signature () == QLatin1String {"iissssisqaayu"})
            {
              resolved (instance, message);
            }
        }
      else
        {
          // "Failure" concerns this one instance. A host without an IPv4
          // address is resolved once more without any address; after that
          // the instance stays unresolved.
          resolvers_.remove (path);
          freeObject (bus_, daemon_, path, resolverInterface ());
          auto const known = instances_.find (instance);
          if (known != instances_.end ())
            {
              known->second.path.clear ();
              if (known->second.withAddress)
                {
                  resolve (instance, false);
                }
            }
        }
    }
  else if (member == QLatin1String {"Failure"})
    {
      fail (QStringLiteral ("the Avahi daemon has stopped browsing: %1")
            .arg (arguments.value (0).toString ()));
    }
  else if (message.signature () == QLatin1String {"iisssu"})
    {
      Instance const instance {arguments.at (0).toInt (), arguments.at (1).toInt ()
                               , arguments.at (2).toString (), arguments.at (3).toString ()
                               , arguments.at (4).toString ()};
      if (member == QLatin1String {"ItemNew"})
        {
          added (instance);
        }
      else
        {
          removed (instance);
        }
    }
}

void ServiceBrowserAvahi::handleHeld ()
{
  QPointer<ServiceBrowserAvahi> const self {this};
  auto const browse = browse_;
  auto const held = held_;
  held_.clear ();
  for (auto const& message : held)
    {
      handle (message);         // holds it again when it may still be of use
      if (!self || !active_ || browse != browse_)
        {
          return;               // a receiver has stopped, restarted or deleted the browser
        }
    }
}

// A resolver for the instance, kept open while the instance is there: it
// tells again when the service changes. An instance is one report of the
// daemon's browser, and the limit counts these, not the services.
void ServiceBrowserAvahi::added (Instance const& instance)
{
  if (instances_.count (instance) || instances_.size () >= static_cast<std::size_t> (maximumInstances))
    {
      return;
    }
  resolve (instance, true);
}

void ServiceBrowserAvahi::resolve (Instance const& instance, bool withAddress)
{
  auto const serial = ++serial_;
  instances_[instance] = Resolver {serial, withAddress, QString {}, QByteArray {}, QByteArray {}};
  auto call = methodCall (daemon_, QStringLiteral ("/"), serverInterface ()
                          , QStringLiteral ("ServiceResolverNew"));
  call << instance.interfaceIndex << instance.protocol << instance.name << instance.type
       << instance.domain << (withAddress ? ipv4 : anyProtocol) << (withAddress ? quint32 {0} : noAddress);
  ask (call, resolverInterface (), [this, instance, serial] (Answer const& answer) {
      resolverMade (instance, serial, answer);
    });
}

void ServiceBrowserAvahi::removed (Instance const& instance)
{
  auto const known = instances_.find (instance);
  if (known == instances_.end ())
    {
      return;
    }
  if (!known->second.path.isEmpty ())
    {
      resolvers_.remove (known->second.path);
      freeObject (bus_, daemon_, known->second.path, resolverInterface ());
    }
  instances_.erase (known);

  // The service is lost on this interface when the last protocol has gone.
  for (auto const& other : instances_)
    {
      if (other.first.isSameService (instance))
        {
          return;
        }
    }
  auto const record = instance.record ();
  if (told_.erase ({record.id (), record.interfaceIndex}))
    {
      Q_EMIT serviceLost (record.id (), record.interfaceIndex);
    }
}

void ServiceBrowserAvahi::resolved (Instance const& instance, QDBusMessage const& message)
{
  auto const arguments = message.arguments ();
  // The names are the browser's, so that they are the same when the instance
  // is withdrawn.
  auto record = instance.record ();
  record.host = arguments.at (5).toString ().toUtf8 ();
  record.address = ipv4Address (arguments.at (7).toString ());
  record.port = static_cast<quint16> (arguments.at (8).toUInt ());
  record.txt = txtPairs (qdbus_cast<QList<QByteArray>> (arguments.at (9)));

  auto const known = instances_.find (instance);
  if (known != instances_.end ())
    {
      known->second.host = record.host;
      known->second.address = record.address;
    }
  if (record.address.isEmpty ())
    {
      // The other protocol's report of this service on this interface may
      // have the address of the same host.
      for (auto const& other : instances_)
        {
          if (other.first.isSameService (instance) && other.second.host == record.host
              && !other.second.address.isEmpty ())
            {
              record.address = other.second.address;
              break;
            }
        }
    }
  told_.insert ({record.id (), record.interfaceIndex});
  Q_EMIT serviceFound (record);
}

// Gives back what the daemon made for this browse, unless the daemon is gone
// and all of it with it. Answers and signals that are still to come find
// nothing to belong to.
void ServiceBrowserAvahi::close (bool daemonIsThere)
{
  if (!active_)
    {
      return;
    }
  active_ = false;
  ++browse_;
  asked_ = 0;
  listen (false);
  if (watcher_)
    {
      watcher_->disconnect (this);
      watcher_->deleteLater (); // it may be telling what led here
      watcher_ = nullptr;
    }
  if (daemonIsThere)
    {
      if (!browser_.isEmpty ())
        {
          freeObject (bus_, daemon_, browser_, browserInterface ());
        }
      for (auto resolver = resolvers_.constBegin (); resolver != resolvers_.constEnd (); ++resolver)
        {
          freeObject (bus_, daemon_, resolver.key (), resolverInterface ());
        }
    }
  daemon_.clear ();
  browser_.clear ();
  instances_.clear ();
  resolvers_.clear ();
  told_.clear ();
  held_.clear ();
}

void ServiceBrowserAvahi::fail (QString const& reason, bool daemonIsThere)
{
  close (daemonIsThere);
  Q_EMIT failed (reason);
}
