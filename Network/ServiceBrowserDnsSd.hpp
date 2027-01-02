// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

#include <QString>

#include "ServiceBrowser.hpp"

// The browser for systems with Apple's DNS-SD interface (dns_sd.h). All of it
// runs in the thread of this object, which needs an event loop.
//
// A service is reported as soon as its host and port are known, without an
// address. When the system then gives an IPv4 address for the host on the
// interface of the service, the service is reported once more, with it.
class ServiceBrowserDnsSd final
  : public ServiceBrowser
{
  Q_OBJECT

public:
  // interfaceIndex 0 browses every interface
  explicit ServiceBrowserDnsSd (QObject * parent = nullptr, quint32 interfaceIndex = 0);
  ~ServiceBrowserDnsSd () override;

  void start (QString const& type) override;
  void stop () override;

private:
  struct Connection;

  void fail (qint32 error);

  quint32 const interfaceIndex_;
  QString type_;                            // what connection_ browses for
  std::shared_ptr<Connection> connection_;  // empty when stopped
};
