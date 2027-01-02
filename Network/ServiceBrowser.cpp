// SPDX-License-Identifier: GPL-3.0-or-later
#include "ServiceBrowser.hpp"

#include "wsjtx_config.h"
#if HAVE_SERVICE_DISCOVERY_DNS_SD
#include "ServiceBrowserDnsSd.hpp"
#elif HAVE_SERVICE_DISCOVERY_WINDNS
#include "ServiceBrowserWindows.hpp"
#elif HAVE_SERVICE_DISCOVERY_AVAHI
#include "ServiceBrowserAvahi.hpp"
#endif

QByteArray ServiceRecord::id () const
{
  return instance + '\n' + type + '\n' + domain;
}

ServiceBrowser::ServiceBrowser (QObject * parent)
  : QObject {parent}
{
}

ServiceBrowser * ServiceBrowser::createSystemBrowser (QObject * parent)
{
#if HAVE_SERVICE_DISCOVERY_DNS_SD
  return new ServiceBrowserDnsSd {parent};
#elif HAVE_SERVICE_DISCOVERY_WINDNS
  // A Windows without the functions has no browser: the box is as before.
  if (!ServiceBrowserWindows::available ())
    {
      return nullptr;
    }
  return new ServiceBrowserWindows {parent};
#elif HAVE_SERVICE_DISCOVERY_AVAHI
  return new ServiceBrowserAvahi {parent};
#else
  Q_UNUSED (parent);
  return nullptr;
#endif
}
