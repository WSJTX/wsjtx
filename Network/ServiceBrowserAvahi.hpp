// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <map>
#include <set>
#include <utility>

#include <QByteArray>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingReply>
#include <QHash>
#include <QList>
#include <QString>

#include "ServiceBrowser.hpp"

class QDBusServiceWatcher;

// The browser for systems with the Avahi daemon. It talks to the daemon over
// D-Bus and uses no Avahi library. All of it runs in the thread of this
// object, which needs an event loop, and nothing here waits for the daemon.
class ServiceBrowserAvahi final
  : public ServiceBrowser
{
  Q_OBJECT

public:
  // Bounds what a flood of announcements can do. What comes above it is not
  // looked at. It counts the reports of the daemon's browser, not the
  // services: one service seen on two interfaces with IPv4 and IPv6 takes
  // four of the places.
  static constexpr int maximumInstances {256};

  // The bus and the daemon's name on it are parameters for tests. Qt connects
  // to the system bus when it is first asked for, and waits for that: it is a
  // socket of this machine.
  explicit ServiceBrowserAvahi (QObject * parent = nullptr
                                , QDBusConnection const& bus = QDBusConnection::systemBus ()
                                , QString const& service = QStringLiteral ("org.freedesktop.Avahi"));
  ~ServiceBrowserAvahi () override;

  void start (QString const& type) override;
  void stop () override;

private:
  // What the daemon's browser tells apart. It reports a service once for each
  // interface and for each of IPv4 and IPv6 there.
  struct Instance
  {
    int interfaceIndex;
    int protocol;
    QString name;
    QString type;
    QString domain;

    bool operator < (Instance const&) const;
    bool isSameService (Instance const&) const;  // on the same interface, whatever the protocol
    ServiceRecord record () const;               // as far as the browser knows it
  };
  struct Resolver
  {
    quint64 serial;             // tells this request from an earlier one for the same instance
    bool withAddress;           // asks for an IPv4 address of the host too
    QString path;               // empty until the daemon has named it, and after it failed
    QByteArray host;            // what it told last
    QByteArray address;
  };
  using Answer = QDBusPendingReply<QDBusObjectPath>;

  Q_SLOT void received (QDBusMessage const&);

  bool listen (bool on);
  void findDaemon ();
  void makeBrowser (QString const& daemon);
  void ask (QDBusMessage const& call, QString const& interface
            , std::function<void (Answer const&)> answered);
  void browserMade (Answer const&);
  void resolve (Instance const&, bool withAddress);
  void resolverMade (Instance const&, quint64 serial, Answer const&);
  void handle (QDBusMessage const&);
  void handleHeld ();
  void added (Instance const&);
  void removed (Instance const&);
  void resolved (Instance const&, QDBusMessage const&);
  void close (bool daemonIsThere);
  void fail (QString const& reason, bool daemonIsThere = true);

  QDBusConnection bus_;
  QString const service_;
  QString type_;                // what is browsed for while active_
  bool active_ {false};
  quint64 browse_ {0};          // counts the browses that have ended: tells a late answer
  quint64 serial_ {0};
  int asked_ {0};               // requests of this browse that the daemon has not answered
  QDBusServiceWatcher * watcher_ {nullptr};
  QString daemon_;              // the daemon's own name on the bus; empty until the bus has told it
  QString browser_;             // the path of the daemon's browser; empty until it is named
  std::map<Instance, Resolver> instances_;  // what the daemon's browser has reported
  QHash<QString, Instance> resolvers_;      // by the path of the daemon's resolver
  std::set<std::pair<QByteArray, quint32>> told_;  // id and interface of what serviceFound told
  QList<QDBusMessage> held_;    // signals of objects that the daemon may not have named yet
};
