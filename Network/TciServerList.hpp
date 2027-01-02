// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include "ServiceBrowser.hpp"

// The TCI servers that a ServiceBrowser reports, as entries ready to be
// shown. Records that cannot be shown or connected to safely are dropped.
class TciServerList
  : public QObject
{
  Q_OBJECT

public:
  struct Entry
  {
    QByteArray id;              // ServiceRecord::id ()
    QString text;               // the announced name, plain text
    QString toolTip;            // exactly the endpoint, plain text
    QString endpoint;           // what a pick writes: IPv4-address:port, or host:port without an IPv4 address
  };

  static constexpr int maximumEntries {64};  // bounds what a flood of announcements can do

  static QString serviceType ();             // "_tci._tcp"

  // The address a pick writes, of the addresses in the order of their
  // interfaces, as RigctldServiceList chooses it: IPv4 only; the first that is
  // not in 169.254.x.x, else the first. 0.0.0.0, multicast and broadcast
  // addresses are skipped. A null address when nothing is left.
  static QHostAddress preferredAddress (QList<QHostAddress> const&);

  // "host:port" for an acceptable host and port, else an empty string. A host
  // that is an address, or ends like one, is not acceptable.
  static QString hostText (QByteArray const& host, quint16 port);

  explicit TciServerList (QObject * parent = nullptr);

  void setBrowser (ServiceBrowser *);  // connects its signals; does not own it; nullptr allowed
  void clear ();                       // forgets everything
  QList<Entry> const& entries () const;  // sorted by name without regard to case, then by id

  Q_SLOT void found (ServiceRecord const&);  // also replaces what is known about the same id and interface
  Q_SLOT void lost (QByteArray const& id, quint32 interfaceIndex);

  Q_SIGNAL void entriesChanged ();     // only when the entries differ from before

private:
  struct Report
  {
    QByteArray host;
    quint16 port {0};
    QHostAddress address;       // the last one given while the host stays the same; null when none
    quint64 sequence {0};       // the higher, the more recent
  };

  struct Server
  {
    QString name;
    QMap<quint32, Report> reports;  // the latest per interface
  };

  static QString endpoint (Server const&);
  void update ();

  QPointer<ServiceBrowser> browser_;
  QMap<QByteArray, Server> servers_;  // by id
  QList<Entry> entries_;
  quint64 sequence_ {0};
};
