// SPDX-License-Identifier: GPL-3.0-or-later
#include "ServiceBrowserDnsSd.hpp"

#include <arpa/inet.h>
#include <dns_sd.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

#include <QSocketNotifier>
#include <QtEndian>

namespace
{
  // The pairs in the announced order. Strings without a key are left out, as
  // RFC 6763 section 6.4 asks.
  QList<QPair<QByteArray, QByteArray>> txtPairs (uint16_t size, unsigned char const * data)
  {
    QList<QPair<QByteArray, QByteArray>> pairs;
    auto const count = TXTRecordGetCount (size, data);
    for (uint16_t index = 0; index < count; ++index)
      {
        char key[256];          // the longest possible key and its final zero
        uint8_t valueSize {0};
        void const * value {nullptr};
        if (!TXTRecordGetItemAtIndex (size, data, index, sizeof key, key, &valueSize, &value) && key[0])
          {
            // null without '=', empty but not null with nothing after it
            pairs.append ({QByteArray {key}, QByteArray {static_cast<char const *> (value), valueSize}});
          }
      }
    return pairs;
  }

  // The IPv4 address in dotted decimal; empty when it is of another family.
  QByteArray ipv4Text (sockaddr const * address)
  {
    if (!address || AF_INET != address->sa_family)
      {
        return {};
      }
    sockaddr_in ipv4;
    std::memcpy (&ipv4, address, sizeof ipv4);
    char text[INET_ADDRSTRLEN];
    return inet_ntop (AF_INET, &ipv4.sin_addr, text, sizeof text) ? QByteArray {text} : QByteArray {};
  }

  // in 169.254.0.0/16
  bool isLinkLocal (QByteArray const& address)
  {
    return address.startsWith ("169.254.");
  }

  // For the log, so not translated.
  QString errorText (qint32 error)
  {
    auto const text = QStringLiteral ("DNS-SD error %1").arg (error);
    switch (error)
      {
      case kDNSServiceErr_PolicyDenied:
        return text + QStringLiteral (" (local network access was refused)");
      case kDNSServiceErr_ServiceNotRunning:
        return text + QStringLiteral (" (the DNS-SD service is not running)");
      default:
        return text;
      }
  }
}

// One connection to the system's DNS-SD service. The browse, every resolve and
// every request for an address share it, so that a network with many announced
// services costs this program one socket and not one for each of them.
//
// A found service is resolved, which gives its host, port and TXT data, and
// reported. Then the IPv4 address of the host is asked for on the interface of
// the service, and the service is reported once more with it. A service has
// at most one of the two requests open at a time.
//
// Any signal may make its receiver stop, restart or delete the browser. So
// each callback below emits at most one signal, as the last thing it does, and
// whoever calls DNSServiceProcessResult holds the connection until it returns.
struct ServiceBrowserDnsSd::Connection final
{
  struct Request
  {
    Connection * connection;
    DNSServiceRef request;
    // For a resolve, what the browse knows. For an address request all but
    // the address; it is empty or a link-local one that waits for a better one.
    ServiceRecord record;
  };
  using Key = std::pair<QByteArray, quint32>;  // id and interface

  explicit Connection (ServiceBrowserDnsSd * owner) : owner {owner} {}
  ~Connection () {close ();}
  Connection (Connection const&) = delete;
  Connection& operator = (Connection const&) = delete;

  DNSServiceErrorType open (QByteArray const& type, quint32 interfaceIndex);
  void close ();
  void resolve (ServiceRecord const&);
  void askAddress (ServiceRecord const&);
  void reportAddress (Key);
  bool reportWaitingAddress ();
  void release (Key const&);

  static void DNSSD_API browsed (DNSServiceRef, DNSServiceFlags, uint32_t interfaceIndex
                                 , DNSServiceErrorType, char const * name, char const * type
                                 , char const * domain, void * context);
  static void DNSSD_API resolved (DNSServiceRef, DNSServiceFlags, uint32_t interfaceIndex
                                  , DNSServiceErrorType, char const * fullName, char const * host
                                  , uint16_t port, uint16_t txtSize, unsigned char const * txt
                                  , void * context);
  static void DNSSD_API addressed (DNSServiceRef, DNSServiceFlags, uint32_t interfaceIndex
                                   , DNSServiceErrorType, char const * host, sockaddr const * address
                                   , uint32_t timeToLive, void * context);

  ServiceBrowserDnsSd * const owner;
  DNSServiceRef service {nullptr};  // null when closed
  QSocketNotifier * notifier {nullptr};
  std::map<Key, Request> requests;  // not answered yet; a map because the requests point into it
};

DNSServiceErrorType ServiceBrowserDnsSd::Connection::open (QByteArray const& type, quint32 interfaceIndex)
{
  if (auto const error = DNSServiceCreateConnection (&service))
    {
      service = nullptr;
      return error;
    }
  auto const socket = DNSServiceRefSockFD (service);
  if (-1 == socket)
    {
      return kDNSServiceErr_Unknown;
    }
  auto browse = service;        // a request on a shared connection starts as a copy of it
  if (auto const error = DNSServiceBrowse (&browse, kDNSServiceFlagsShareConnection, interfaceIndex
                                           , type.constData (), nullptr, browsed, this))
    {
      return error;
    }
  // No parent: it has to outlive a browser that is deleted while it delivers.
  notifier = new QSocketNotifier {socket, QSocketNotifier::Read};
  return kDNSServiceErr_NoError;
}

void ServiceBrowserDnsSd::Connection::close ()
{
  if (notifier)
    {
      notifier->setEnabled (false);  // before its socket is closed
      notifier->deleteLater ();      // it may be delivering the event that led here
      notifier = nullptr;
    }
  if (service)
    {
      DNSServiceRefDeallocate (service);  // and with it every request that shares it
      service = nullptr;
    }
  requests.clear ();
}

// An error here or in the answer concerns this one instance: it is not
// reported, and browsing goes on. When the connection itself is broken,
// DNSServiceProcessResult says so.
void ServiceBrowserDnsSd::Connection::resolve (ServiceRecord const& record)
{
  Key const key {record.id (), record.interfaceIndex};
  release (key);
  auto& resolve = requests.emplace (key, Request {this, service, record}).first->second;
  auto const error = DNSServiceResolve (&resolve.request, kDNSServiceFlagsShareConnection
                                        , record.interfaceIndex, record.instance.constData ()
                                        , record.type.constData (), record.domain.constData ()
                                        , resolved, &resolve);
  if (error)
    {
      requests.erase (key);     // there is no request to release
    }
}

// The same holds here: without an answer, or with an error in it, the service
// stays as it was reported, without an address. The request waits for an
// answer for as long as the service is there.
void ServiceBrowserDnsSd::Connection::askAddress (ServiceRecord const& record)
{
  Key const key {record.id (), record.interfaceIndex};
  release (key);
  auto& request = requests.emplace (key, Request {this, service, record}).first->second;
  auto const error = DNSServiceGetAddrInfo (&request.request, kDNSServiceFlagsShareConnection
                                            , record.interfaceIndex, kDNSServiceProtocol_IPv4
                                            , record.host.constData (), addressed, &request);
  if (error)
    {
      requests.erase (key);     // there is no request to release
    }
}

// Report the service of an address request with the address it has got. This
// emits, so that afterwards the connection may be closed and its owner gone.
// The key is a copy because releasing the request frees the one in the map.
void ServiceBrowserDnsSd::Connection::reportAddress (Key key)
{
  auto const record = requests.at (key).record;
  release (key);                // one address is enough
  Q_EMIT owner->serviceFound (record);
}

// Report one service whose link-local address waits for a better one; false
// when there is none. This emits as well.
bool ServiceBrowserDnsSd::Connection::reportWaitingAddress ()
{
  auto const waiting = std::find_if (requests.cbegin (), requests.cend (), [] (auto const& request) {
      return !request.second.record.address.isEmpty ();
    });
  if (waiting == requests.cend ())
    {
      return false;
    }
  reportAddress (waiting->first);
  return true;
}

void ServiceBrowserDnsSd::Connection::release (Key const& key)
{
  auto const request = requests.find (key);
  if (request != requests.end ())
    {
      DNSServiceRefDeallocate (request->second.request);
      requests.erase (request);
    }
}

void DNSSD_API ServiceBrowserDnsSd::Connection::browsed (DNSServiceRef, DNSServiceFlags flags
                                                         , uint32_t interfaceIndex
                                                         , DNSServiceErrorType error, char const * name
                                                         , char const * type, char const * domain
                                                         , void * context)
{
  auto * const self = static_cast<Connection *> (context);
  auto * const owner = self->owner;
  if (error)
    {
      owner->fail (error);
      return;
    }

  ServiceRecord record;
  record.instance = name;
  record.type = type;
  if (record.type.endsWith ('.'))
    {
      record.type.chop (1);
    }
  record.domain = domain;
  record.interfaceIndex = interfaceIndex;
  if (flags & kDNSServiceFlagsAdd)
    {
      self->resolve (record);
    }
  else
    {
      self->release ({record.id (), interfaceIndex});
      Q_EMIT owner->serviceLost (record.id (), interfaceIndex);
    }
}

void DNSSD_API ServiceBrowserDnsSd::Connection::resolved (DNSServiceRef, DNSServiceFlags, uint32_t
                                                          , DNSServiceErrorType error, char const *
                                                          , char const * host, uint16_t port
                                                          , uint16_t txtSize, unsigned char const * txt
                                                          , void * context)
{
  auto * const resolve = static_cast<Request *> (context);
  auto * const self = resolve->connection;
  auto record = resolve->record;
  if (!error)
    {
      record.host = host;
      record.port = qFromBigEndian (port);
      record.txt = txtPairs (txtSize, txt);
    }
  // One answer is enough. Releasing the request may free what host and txt
  // point to, so this comes after the copies.
  self->release ({record.id (), record.interfaceIndex});
  if (!error)
    {
      // The answer to this comes through DNSServiceProcessResult like every
      // other, so not before the service has been reported without an address.
      self->askAddress (record);
      Q_EMIT self->owner->serviceFound (record);
    }
}

void DNSSD_API ServiceBrowserDnsSd::Connection::addressed (DNSServiceRef, DNSServiceFlags flags, uint32_t
                                                           , DNSServiceErrorType error, char const *
                                                           , sockaddr const * address, uint32_t
                                                           , void * context)
{
  auto * const request = static_cast<Request *> (context);
  auto * const self = request->connection;
  Key const key {request->record.id (), request->record.interfaceIndex};

  // A host may have several addresses. The first that is not link-local is
  // taken at once. A link-local one is taken when no more answers are queued;
  // until then it waits in the record, where a better one replaces it.
  auto& waiting = request->record.address;
  auto best = false;
  if (!error && (flags & kDNSServiceFlagsAdd))
    {
      auto const found = ipv4Text (address);  // a copy of what address points to
      best = !found.isEmpty () && !isLinkLocal (found);
      if (best || waiting.isEmpty ())
        {
          waiting = found;
        }
    }
  if (!waiting.isEmpty () && (best || error || !(flags & kDNSServiceFlagsMoreComing)))
    {
      self->reportAddress (key);
    }
  else if (error)
    {
      self->release (key);      // as after a failed resolve: nothing is reported
    }
}

ServiceBrowserDnsSd::ServiceBrowserDnsSd (QObject * parent, quint32 interfaceIndex)
  : ServiceBrowser {parent}
  , interfaceIndex_ {interfaceIndex}
{
}

ServiceBrowserDnsSd::~ServiceBrowserDnsSd ()
{
  stop ();
}

void ServiceBrowserDnsSd::start (QString const& type)
{
  if (connection_ && type == type_)
    {
      return;
    }
  stop ();

  type_ = type;
  connection_ = std::make_shared<Connection> (this);
  if (auto const error = connection_->open (type.toUtf8 (), interfaceIndex_))
    {
      fail (error);
      return;
    }
  std::weak_ptr<Connection> const current {connection_};
  connect (connection_->notifier, &QSocketNotifier::activated, this, [this, current] {
      auto const connection = current.lock ();
      if (!connection || !connection->service) return;
      auto const error = DNSServiceProcessResult (connection->service);
      // A closed connection means that this browser was stopped in there, and
      // perhaps restarted or deleted.
      if (error)
        {
          if (connection->service) fail (error);
          return;
        }
      // The answers that were queued have been handled, and those that a
      // link-local address waited for may have been for other requests. Each
      // of these reports may close the connection, like the call above.
      while (connection->service && connection->reportWaitingAddress ())
        {
        }
    });
}

void ServiceBrowserDnsSd::stop ()
{
  if (connection_)
    {
      connection_->close ();    // at once, also when a caller still holds it
      connection_.reset ();
    }
}

void ServiceBrowserDnsSd::fail (qint32 error)
{
  stop ();
  Q_EMIT failed (errorText (error));
}
