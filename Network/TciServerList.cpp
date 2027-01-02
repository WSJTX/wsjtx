// SPDX-License-Identifier: GPL-3.0-or-later
#include "TciServerList.hpp"

#include <algorithm>

#include <QUrl>

namespace
{
  constexpr int max_name_bytes = 63;
  constexpr int max_host_bytes = 253;

  // Other format characters are allowed: some scripts need them.
  bool breaks_line_or_controls (QChar c)
  {
    auto const category = c.category ();
    return category == QChar::Other_Control || category == QChar::Separator_Line
      || category == QChar::Separator_Paragraph;
  }

  // A name comes from the network: it must not turn the direction of the
  // text that is shown with it.
  bool turns_direction (QChar c)
  {
    auto const code = c.unicode ();
    return code == 0x200e || code == 0x200f        // direction marks
      || (code >= 0x202a && code <= 0x202e)        // embeddings and overrides
      || (code >= 0x2066 && code <= 0x2069);       // isolates
  }

  bool acceptable_name (QByteArray const& name)
  {
    if (name.isEmpty () || name.size () > max_name_bytes) return false;
    auto const text = QString::fromUtf8 (name);
    return text.toUtf8 () == name    // else it is not valid UTF-8
      && !text.trimmed ().isEmpty ()  // else its row would look empty
      && std::none_of (text.cbegin (), text.cend (), breaks_line_or_controls)
      && std::none_of (text.cbegin (), text.cend (), turns_direction);
  }

  // 0.0.0.0, multicast and broadcast are not the address of a server
  bool server_address (QHostAddress const& address)
  {
    return address.protocol () == QAbstractSocket::IPv4Protocol && address.toIPv4Address ()
      && !address.isMulticast () && !address.isBroadcast ();
  }

  bool is_digit (char c)
  {
    return c >= '0' && c <= '9';
  }

  bool host_character (char c)
  {
    return is_digit (c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.';
  }

  // A browser gives a host with or without its final dot.
  bool same_host (QByteArray a, QByteArray b)
  {
    if (a.endsWith ('.')) a.chop (1);
    if (b.endsWith ('.')) b.chop (1);
    return !a.compare (b, Qt::CaseInsensitive);
  }
}

QString TciServerList::serviceType ()
{
  return QStringLiteral ("_tci._tcp");
}

QHostAddress TciServerList::preferredAddress (QList<QHostAddress> const& addresses)
{
  QHostAddress first;
  for (auto const& address : addresses)
    {
      if (!server_address (address)) continue;
      // 169.254.0.0/16 is of use on one network segment only
      if (!address.isLinkLocal ()) return address;
      if (first.isNull ()) first = address;
    }
  return first;
}

QString TciServerList::hostText (QByteArray const& host, quint16 port)
{
  auto name = host;
  if (name.endsWith ('.')) name.chop (1);
  if (!port || name.isEmpty () || name.size () > max_host_bytes
      || !std::all_of (name.cbegin (), name.cend (), host_character))
    {
      return {};
    }

  // No host name ends in a label of digits only, but an address does, and an
  // address is never taken from text. An empty last label is refused as well:
  // it could follow an address.
  auto const last_label = name.mid (name.lastIndexOf ('.') + 1);
  if (std::all_of (last_label.cbegin (), last_label.cend (), is_digit)) return {};

  // the text must mean this host and this port, and nothing else, to QUrl
  auto const plain = QString::fromLatin1 (name);
  auto const text = plain + ':' + QString::number (port);
  QUrl const url {"ws://" + text};
  if (!url.isValid () || url.host ().compare (plain, Qt::CaseInsensitive) || url.port () != port
      || !url.userName ().isEmpty () || !url.password ().isEmpty () || !url.path ().isEmpty ()
      || url.hasQuery () || url.hasFragment ())
    {
      return {};
    }
  return text;
}

TciServerList::TciServerList (QObject * parent)
  : QObject {parent}
{
}

void TciServerList::setBrowser (ServiceBrowser * browser)
{
  if (browser_)
    {
      browser_->disconnect (this);
    }
  browser_ = browser;
  if (browser_)
    {
      connect (browser_, &ServiceBrowser::serviceFound, this, &TciServerList::found);
      connect (browser_, &ServiceBrowser::serviceLost, this, &TciServerList::lost);
    }
}

void TciServerList::clear ()
{
  servers_.clear ();
  update ();
}

auto TciServerList::entries () const -> QList<Entry> const&
{
  return entries_;
}

void TciServerList::found (ServiceRecord const& record)
{
  // the browser is shared: it may report other types
  auto type = record.type;
  if (type.endsWith ('.')) type.chop (1);
  if (type.compare (serviceType ().toLatin1 (), Qt::CaseInsensitive)) return;

  auto const id = record.id ();
  auto const server = servers_.value (id);
  auto const interface_index = record.interfaceIndex;

  QHostAddress address {QString::fromLatin1 (record.address)};
  if (!server_address (address))
    {
      // The system may withdraw a host's address a moment before the service
      // itself: without a new address, the same host on the same interface
      // keeps the one it had.
      auto const known = server.reports.value (interface_index);
      address = same_host (known.host, record.host) ? known.address : QHostAddress {};
    }

  // a bad record is dropped, and leaves what was known before as it was
  if (!acceptable_name (record.instance) || !record.port
      || (address.isNull () && hostText (record.host, record.port).isEmpty ()))
    {
      return;
    }

  if (!servers_.contains (id) && servers_.size () >= maximumEntries) return;
  auto& listed = servers_[id];
  listed.name = QString::fromUtf8 (record.instance);
  listed.reports[interface_index] = {record.host, record.port, address, ++sequence_};
  update ();
}

void TciServerList::lost (QByteArray const& id, quint32 interfaceIndex)
{
  auto const server = servers_.find (id);
  if (server == servers_.end ()) return;
  server->reports.remove (interfaceIndex);
  if (server->reports.isEmpty ()) servers_.erase (server);
  update ();
}

// The preferred address of the interfaces in their order, else the host name,
// with the port of the most recent report. Never empty: found () keeps only
// reports that have an address or an acceptable host.
QString TciServerList::endpoint (Server const& server)
{
  Report const * latest {nullptr};
  QList<QHostAddress> addresses;
  for (auto const& report : server.reports)  // in the order of the interfaces
    {
      addresses << report.address;
      if (!latest || report.sequence > latest->sequence) latest = &report;
    }
  auto const address = preferredAddress (addresses);
  if (address.isNull ()) return hostText (latest->host, latest->port);
  return address.toString () + ':' + QString::number (latest->port);
}

// Rebuild the entries and say so only when they differ from before.
void TciServerList::update ()
{
  QList<Entry> entries;
  for (auto server = servers_.cbegin (); server != servers_.cend (); ++server)
    {
      auto const text = endpoint (server.value ());
      if (!text.isEmpty ())     // a safeguard only: see endpoint ()
        {
          entries << Entry {server.key (), server->name, text, text};
        }
    }
  std::sort (entries.begin (), entries.end (), [] (Entry const& a, Entry const& b) {
      auto const order = a.text.compare (b.text, Qt::CaseInsensitive);
      return order ? order < 0 : a.id < b.id;
    });
  auto const same = [] (Entry const& a, Entry const& b) {
    return a.id == b.id && a.text == b.text && a.toolTip == b.toolTip && a.endpoint == b.endpoint;
  };
  if (!std::equal (entries.cbegin (), entries.cend (), entries_.cbegin (), entries_.cend (), same))
    {
      entries_ = entries;
      Q_EMIT entriesChanged ();
    }
}
