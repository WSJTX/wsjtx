// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPair>
#include <QString>

// One announced DNS-SD service instance, as the network told it. Nothing
// here is checked: the names and values come from whoever announced them.
struct ServiceRecord
{
  QByteArray instance;          // the announced name, as bytes
  QByteArray type;              // for example "_rigctld._tcp"
  QByteArray domain;            // for example "local."
  quint32 interfaceIndex {0};   // the interface this report came from
  QByteArray host;              // target host, with or without a final dot
  quint16 port {0};             // host byte order
  QList<QPair<QByteArray, QByteArray>> txt;  // announced order; a key without '=' has a null value
  QByteArray address;           // IPv4 address of host as the system resolved it for this report,
                                // in dotted decimal ("192.0.2.7"); empty when it gave none

  QByteArray id () const;       // instance + '\n' + type + '\n' + domain
};
Q_DECLARE_METATYPE (ServiceRecord)

// Watches the network for the instances of one service type. There is one
// implementation for each system that can do this.
class ServiceBrowser
  : public QObject
{
  Q_OBJECT

public:
  using Factory = ServiceBrowser * (*) (QObject * parent);

  explicit ServiceBrowser (QObject * parent = nullptr);

  virtual void start (QString const& type) = 0;  // no effect when already browsing this type
  virtual void stop () = 0;                      // no effect when stopped; no signal after it

  static ServiceBrowser * createSystemBrowser (QObject * parent);  // nullptr when this build has none

  // A service may be reported again: take the new record in place of the old
  // one. A change that comes without a withdrawal may go unnoticed.
  Q_SIGNAL void serviceFound (ServiceRecord const&);
  Q_SIGNAL void serviceLost (QByteArray const& id, quint32 interfaceIndex);
  Q_SIGNAL void failed (QString const& reason);        // for the log, not translated
};
