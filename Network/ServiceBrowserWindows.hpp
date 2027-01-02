// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

#include <QString>

#include "ServiceBrowser.hpp"

// The browser for Windows 10 and later, with the DNS-SD functions of the
// system's dnsapi.dll. They are looked up when first asked for, so that a
// program with this class in it starts on a Windows without them. Windows
// answers on threads of its own; everything else runs in the thread of this
// object, which needs an event loop.
//
// The interface of every report is 0: Windows browses all interfaces at once
// and does not say where an instance was seen. Windows reports an instance
// over and over; it is passed on again only when something about it changed.
// An answer to the browse that has the host, the port and the TXT data of an
// instance is all that is needed; Windows is asked to resolve an instance
// only when its answer lacks one of them. The IPv4 address of the host is
// reported when an answer has one: an instance is reported without it, and
// again when it comes.
class ServiceBrowserWindows final
  : public ServiceBrowser
{
  Q_OBJECT

public:
  explicit ServiceBrowserWindows (QObject * parent = nullptr);
  ~ServiceBrowserWindows () override;

  static bool available ();     // false on a Windows without the functions

  void start (QString const& type) override;
  void stop () override;

private:
  friend class TestServiceBrowserWindows;
  struct Requests;

  // For the test, which cannot make a network say everything that a browser
  // must take: as if Windows had answered the browse that is going on, with
  // this status and this list of DNS_RECORDW, or the resolve that is going on
  // for this full name, with this status and this DNS_SERVICE_INSTANCE. What
  // is handed in stays the caller's.
  void browseAnswered (quint32 status, void const * records);
  void resolveAnswered (QString const& name, quint32 status, void const * instance);
  static int resolvesWithWindows ();  // given to Windows and not cancelled, by all browsers
  void fail (QString const& reason);

  QString type_;                       // what requests_ browses for
  std::unique_ptr<Requests> requests_;  // empty when stopped
};
