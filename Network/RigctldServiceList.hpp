// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include "ServiceBrowser.hpp"

// The rigctld daemons that a ServiceBrowser reports, as entries ready to be
// shown. Records of another service type are dropped, and so are records
// that cannot be shown or connected to safely.
class RigctldServiceList
  : public QObject
{
  Q_OBJECT

public:
  struct Entry
  {
    QByteArray id;              // ServiceRecord::id ()
    QString text;               // the name and what the daemon offers, plain text
    QString toolTip;            // rich text
    QString endpoint;           // address:port, or host:port for a daemon without a usable IPv4 address
  };

  static constexpr int maximumEntries {64};  // bounds what a flood of announcements can do

  static QString serviceType ();

  explicit RigctldServiceList (QObject * parent = nullptr);

  void setBrowser (ServiceBrowser *);  // connects its signals; does not own it; nullptr allowed
  void clear ();                       // forgets everything
  QList<Entry> const& entries () const;  // sorted by name without regard to case, then by id

  Q_SLOT void found (ServiceRecord const&);  // also replaces what is known about the same id
  Q_SLOT void lost (QByteArray const& id, quint32 interfaceIndex);

  Q_SIGNAL void entriesChanged ();

private:
  struct Daemon
  {
    QString name;
    Entry entry;
    QString server;             // host:port as announced
    QString port;
    QStringList toolTipHead;    // the lines down to the server's
    QStringList toolTipTail;    // the lines after the address's
    // The interfaces that report the daemon, each with the usable address of
    // its report or an empty one. The entry stays while there is any.
    QMap<quint32, QByteArray> addresses;
  };

  static void writeEndpoint (Daemon *);
  void update ();

  QPointer<ServiceBrowser> browser_;
  QHash<QByteArray, Daemon> daemons_;
  QList<Entry> entries_;
};
