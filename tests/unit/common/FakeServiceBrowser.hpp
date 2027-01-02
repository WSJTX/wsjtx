// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

#include "Network/ServiceBrowser.hpp"

// A browser with no network: the test says what is announced and withdrawn.
class FakeServiceBrowser final : public ServiceBrowser
{
public:
  using ServiceBrowser::ServiceBrowser;

  int starts {0};
  int stops {0};
  bool running {false};
  bool failsAtStart {false};    // as when the system has no DNS-SD service
  QString type;

  void start (QString const& t) override
  {
    if (running && t == type) return;
    ++starts;
    running = true;
    type = t;
    if (failsAtStart) fail ("no service");
  }
  void stop () override {if (running) {++stops; running = false;}}
  void announce (ServiceRecord const& r) {Q_EMIT serviceFound (r);}
  void withdraw (QByteArray const& id, quint32 interfaceIndex) {Q_EMIT serviceLost (id, interfaceIndex);}
  void fail (QString const& reason) {running = false; Q_EMIT failed (reason);}
};
