// SPDX-License-Identifier: GPL-3.0-or-later
#include "RigctldServiceList.hpp"

#include <algorithm>

#include <QStringList>
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
#include <QStringDecoder>
#else
#include <QTextCodec>
#endif

namespace
{
  // the protocol's own limits
  constexpr int maximumNameSize {255};
  constexpr int maximumTxtSize {1300};

  // false when the bytes are not valid UTF-8
  bool decodeUtf8 (QByteArray const& bytes, QString * text)
  {
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    QStringDecoder decoder {QStringDecoder::Utf8, QStringDecoder::Flag::Stateless};
    *text = decoder.decode (bytes);
    return !decoder.hasError ();
#else
    QTextCodec::ConverterState state;
    *text = QTextCodec::codecForName ("UTF-8")->toUnicode (bytes.constData (), bytes.size (), &state);
    return !state.invalidChars && !state.remainingChars;
#endif
  }

  // false when a character would break the line or turn the direction of the
  // text that follows it
  bool isPlainText (QString const& text)
  {
    return std::none_of (text.begin (), text.end (), [] (QChar character) {
        auto const c = character.unicode ();
        return c < 0x20 || (c >= 0x7f && c <= 0x9f)     // control characters
          || c == 0x2028 || c == 0x2029                 // line and paragraph separator
          || c == 0x200e || c == 0x200f                 // direction marks
          || (c >= 0x202a && c <= 0x202e)               // embeddings and overrides
          || (c >= 0x2066 && c <= 0x2069);              // isolates
      });
  }

  // Only a plain host name keeps its meaning in "host:port".
  bool isPlainHost (QByteArray const& host)
  {
    auto const isLetterOrDigit = [] (char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    return !host.isEmpty () && host.size () <= maximumNameSize && isLetterOrDigit (host.front ())
      && std::all_of (host.begin (), host.end (), [&isLetterOrDigit] (char c) {
          return isLetterOrDigit (c) || c == '-' || c == '.' || c == '_';
        });
  }

  // Only this form is written as an address: four numbers from 0 to 255 with
  // dots between them and nothing else. A number with a zero in front is not
  // taken, because some programs read it as octal. 0.0.0.0 is no host.
  bool isUsableAddress (QByteArray const& address)
  {
    if (address.size () > 15 || address == "0.0.0.0")
      {
        return false;
      }
    auto const numbers = address.split ('.');
    return 4 == numbers.size ()
      && std::all_of (numbers.begin (), numbers.end (), [] (QByteArray const& number) {
          return !number.isEmpty () && number.size () <= 3
            && (1 == number.size () || number.front () != '0')
            && std::all_of (number.begin (), number.end (), [] (char c) {return c >= '0' && c <= '9';})
            && number.toInt () <= 255;
        });
  }

  // in 169.254.0.0/16, which is of use on one network segment only
  bool isLinkLocal (QByteArray const& address)
  {
    return address.startsWith ("169.254.");
  }

  // The DNS compares names without regard to the case of their letters, and a
  // type may be written with a final dot. A record that names no type is
  // taken for one of this type.
  bool isOwnType (QByteArray type)
  {
    if (type.isEmpty ())
      {
        return true;
      }
    if (type.endsWith ('.'))
      {
        type.chop (1);
      }
    return !type.compare (RigctldServiceList::serviceType ().toLatin1 (), Qt::CaseInsensitive);
  }

  // The value of the first pair with this key, without regard to case;
  // false when there is none.
  bool txtValue (ServiceRecord const& record, char const * key, QByteArray * value)
  {
    for (auto const& pair : record.txt)
      {
        if (!pair.first.compare (key, Qt::CaseInsensitive))
          {
            *value = pair.second;
            return true;
          }
      }
    return false;
  }
}

QString RigctldServiceList::serviceType ()
{
  return QStringLiteral ("_rigctld._tcp");
}

RigctldServiceList::RigctldServiceList (QObject * parent)
  : QObject {parent}
{
}

void RigctldServiceList::setBrowser (ServiceBrowser * browser)
{
  if (browser_)
    {
      browser_->disconnect (this);
    }
  browser_ = browser;
  if (browser_)
    {
      connect (browser_, &ServiceBrowser::serviceFound, this, &RigctldServiceList::found);
      connect (browser_, &ServiceBrowser::serviceLost, this, &RigctldServiceList::lost);
    }
}

void RigctldServiceList::clear ()
{
  daemons_.clear ();
  update ();
}

auto RigctldServiceList::entries () const -> QList<Entry> const&
{
  return entries_;
}

void RigctldServiceList::found (ServiceRecord const& record)
{
  if (!isOwnType (record.type))
    {
      return;
    }

  auto host = record.host;
  if (host.endsWith ('.'))
    {
      host.chop (1);
    }
  int txtSize {0};
  for (auto const& pair : record.txt)
    {
      txtSize += pair.first.size () + 1 + pair.second.size ();
    }

  QByteArray rigValue;
  QByteArray streamsValue;
  QByteArray authValue;
  auto const hasRig = txtValue (record, "rig", &rigValue);
  auto const hasStreams = txtValue (record, "streams", &streamsValue);
  txtValue (record, "auth", &authValue);

  QString name;
  QString rig;
  QString streams;
  QString auth;
  if (record.instance.isEmpty () || record.instance.size () > maximumNameSize
      || !decodeUtf8 (record.instance, &name) || name.trimmed ().isEmpty ()
      || !isPlainHost (host) || !record.port || txtSize > maximumTxtSize
      || !decodeUtf8 (rigValue, &rig) || !decodeUtf8 (streamsValue, &streams)
      || !decodeUtf8 (authValue, &auth)
      || !isPlainText (name) || !isPlainText (rig) || !isPlainText (streams))
    {
      return;
    }

  auto const id = record.id ();
  if (!daemons_.contains (id) && daemons_.size () >= maximumEntries)
    {
      return;
    }

  auto const types = streams.split (',');
  QStringList hints;
  auto const receive = types.contains ("AUDIO_RX");
  auto const transmit = types.contains ("AUDIO_TX");
  if (receive && transmit) hints << tr ("audio");
  else if (receive) hints << tr ("receive audio");
  else if (transmit) hints << tr ("transmit audio");
  if (types.contains ("IQ_RX")) hints << tr ("I/Q");
  if (streams == "NONE") hints << tr ("no streams");
  auto const needsPassword = auth == "password";
  if (needsPassword) hints << tr ("needs password");

  auto const port = QString::number (record.port);
  auto const server = QString::fromLatin1 (host) + ':' + port;

  // What this report says replaces what the earlier ones said, but for the
  // addresses: each interface keeps that of its own last report.
  auto& daemon = daemons_[id];
  daemon.name = name;
  daemon.entry.id = id;
  daemon.entry.text = hints.isEmpty () ? name : name + QStringLiteral (" \u2014 ") + hints.join (", ");
  daemon.server = server;
  daemon.port = port;
  daemon.toolTipHead.clear ();
  if (hasRig) daemon.toolTipHead << tr ("Radio: %1").arg (rig.toHtmlEscaped ());
  daemon.toolTipHead << tr ("Server: %1").arg (server.toHtmlEscaped ());
  daemon.toolTipTail.clear ();
  if (hasStreams) daemon.toolTipTail << tr ("Streams: %1").arg (streams.toHtmlEscaped ());
  if (needsPassword) daemon.toolTipTail << tr ("This WSJT-X cannot send a rigctld password.");
  daemon.addresses[record.interfaceIndex] = isUsableAddress (record.address) ? record.address : QByteArray {};
  writeEndpoint (&daemon);
  update ();
}

void RigctldServiceList::lost (QByteArray const& id, quint32 interfaceIndex)
{
  auto const daemon = daemons_.find (id);
  if (daemon == daemons_.end ())
    {
      return;
    }
  daemon->addresses.remove (interfaceIndex);
  if (daemon->addresses.isEmpty ())
    {
      daemons_.erase (daemon);
    }
  else
    {
      writeEndpoint (&daemon.value ());  // the address may have been this interface's
    }
  update ();
}

// What a pick writes, and the tooltip that shows it. The address is that of the
// lowest interface whose address is not link-local; when all are link-local,
// that of the lowest interface; when there is none, the announced host name.
void RigctldServiceList::writeEndpoint (Daemon * daemon)
{
  QByteArray address;
  for (auto const& candidate : daemon->addresses)  // in the order of the interfaces
    {
      if (candidate.isEmpty ()) continue;
      if (!isLinkLocal (candidate))
        {
          address = candidate;
          break;
        }
      if (address.isEmpty ()) address = candidate;
    }

  auto lines = daemon->toolTipHead;
  if (address.isEmpty ())
    {
      daemon->entry.endpoint = daemon->server;
    }
  else
    {
      auto const text = QString::fromLatin1 (address);
      daemon->entry.endpoint = text + ':' + daemon->port;
      lines << tr ("Address: %1").arg (text.toHtmlEscaped ());
    }
  lines << daemon->toolTipTail;
  daemon->entry.toolTip = "<qt>" + lines.join ("<br>") + "</qt>";
}

// Rebuild the entries and say so only when they differ from before.
void RigctldServiceList::update ()
{
  auto daemons = daemons_.values ();
  std::sort (daemons.begin (), daemons.end (), [] (Daemon const& a, Daemon const& b) {
      auto const order = a.name.compare (b.name, Qt::CaseInsensitive);
      return order ? order < 0 : a.entry.id < b.entry.id;
    });
  QList<Entry> entries;
  for (auto const& daemon : daemons)
    {
      entries << daemon.entry;
    }
  auto const same = [] (Entry const& a, Entry const& b) {
    return a.id == b.id && a.text == b.text && a.toolTip == b.toolTip && a.endpoint == b.endpoint;
  };
  if (!std::equal (entries.cbegin (), entries.cend (), entries_.cbegin (), entries_.cend (), same))
    {
      entries_ = entries;
      Q_EMIT entriesChanged ();
    }
}
