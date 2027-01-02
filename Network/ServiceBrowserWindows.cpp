// SPDX-License-Identifier: GPL-3.0-or-later
#include "ServiceBrowserWindows.hpp"

#include <windows.h>
#include <windns.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <QMetaObject>

// missing in older headers
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace
{
  using Txt = QList<QPair<QByteArray, QByteArray>>;

  // What a flood of announcements can make this browser hold.
  constexpr std::size_t maximumInstances {256};
  constexpr std::size_t maximumResolves {32};

  // The resolves that Windows was given and has not been told to cancel, of
  // all browsers. Windows keeps memory and handles for each of them, also
  // when it was answered; a test sees here that they are given back.
  std::atomic<int> resolvesHeld {0};

  // The functions of dnsapi.dll that this class uses. Nothing is linked for
  // them: a program that names them does not start on a Windows without them.
  // Their types are written out, so that the header need only declare the
  // structures.
  struct Functions
  {
    DNS_STATUS (WINAPI * browse) (PDNS_SERVICE_BROWSE_REQUEST, PDNS_SERVICE_CANCEL) {nullptr};
    DNS_STATUS (WINAPI * cancelBrowse) (PDNS_SERVICE_CANCEL) {nullptr};
    DNS_STATUS (WINAPI * resolve) (PDNS_SERVICE_RESOLVE_REQUEST, PDNS_SERVICE_CANCEL) {nullptr};
    DNS_STATUS (WINAPI * cancelResolve) (PDNS_SERVICE_CANCEL) {nullptr};
    VOID (WINAPI * freeInstance) (PDNS_SERVICE_INSTANCE) {nullptr};
    VOID (WINAPI * freeRecords) (PVOID, DNS_FREE_TYPE) {nullptr};  // DnsFree
    bool complete {false};
  };

  template<typename Function>
  bool find (HMODULE library, char const * name, Function& function)
  {
    // by way of void (*) (), which the compiler lets become any function pointer
    function = reinterpret_cast<Function> (reinterpret_cast<void (*) ()> (GetProcAddress (library, name)));
    return function;
  }

  // Looked up once. The library stays loaded: Windows may still be on its way
  // out of an answer when the last browser is gone.
  Functions const& functions ()
  {
    static Functions const found = [] {
      Functions all;
      if (auto const library = LoadLibraryExW (L"dnsapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        {
          all.complete = find (library, "DnsServiceBrowse", all.browse)
            && find (library, "DnsServiceBrowseCancel", all.cancelBrowse)
            && find (library, "DnsServiceResolve", all.resolve)
            && find (library, "DnsServiceResolveCancel", all.cancelResolve)
            && find (library, "DnsServiceFreeInstance", all.freeInstance)
            && find (library, "DnsFree", all.freeRecords);
        }
      return all;
    } ();
    return found;
  }

  // Windows is given a number with each request and hands it back with every
  // answer, on a thread of its own, or on the thread that cancels the request.
  // This table says whose request a number is. A browser takes its numbers out
  // before it tells Windows to stop, and an answer holds the lock from looking
  // its number up until its news is on the way to the browser's thread. So an
  // answer finds a living browser, or nothing.
  struct Pending
  {
    quintptr add (ServiceBrowserWindows * owner)
    {
      std::lock_guard<std::mutex> hold {lock};
      do
        {
          ++last;
        }
      while (!last || owners.count (last));
      owners.emplace (last, owner);
      return last;
    }

    void remove (quintptr number)
    {
      std::lock_guard<std::mutex> hold {lock};
      owners.erase (number);
    }

    std::mutex lock;
    std::unordered_map<quintptr, ServiceBrowserWindows *> owners;
    quintptr last {0};
  };

  // Never deleted: an answer may come while the program ends.
  Pending& pending ()
  {
    static auto * const table = new Pending;
    return *table;
  }

  QByteArray utf8 (wchar_t const * text)
  {
    return QString::fromWCharArray (text).toUtf8 ();
  }

  // One string of a TXT record. Strings without a key are left out, as
  // RFC 6763 section 6.4 asks.
  void appendTxt (Txt& txt, wchar_t const * string)
  {
    auto const text = QString::fromWCharArray (string);
    auto const cut = text.indexOf (QLatin1Char {'='});
    if (!cut || text.isEmpty ()) return;
    if (cut < 0)
      {
        txt.append ({text.toUtf8 (), QByteArray {}});  // null without '='
        return;
      }
    auto const value = text.mid (cut + 1);
    // empty but not null with nothing after the '='
    txt.append ({text.left (cut).toUtf8 (), value.isEmpty () ? QByteArray {""} : value.toUtf8 ()});
  }

  // An IPv4 address as it lies in memory, which is the order it is read in.
  QByteArray dotted (void const * address)
  {
    auto const * const byte = static_cast<unsigned char const *> (address);
    return QByteArray::number (byte[0]) + '.' + QByteArray::number (byte[1]) + '.'
      + QByteArray::number (byte[2]) + '.' + QByteArray::number (byte[3]);
  }

  // an address that a link gives itself, 169.254.0.0/16
  bool linkLocal (QByteArray const& address)
  {
    return address.startsWith ("169.254.");
  }

  // The address to report for a host, of which one may have been reported
  // before. A host on several networks has an address on each, and Windows
  // hands in now one of them, now another, now none: the one that was
  // reported stays. Only an address that a link gave itself gives way, to one
  // that is not such; it is the last choice in an answer too.
  QByteArray chosen (QByteArray const& reported, QList<QByteArray> const& addresses)
  {
    if (!reported.isEmpty () && !linkLocal (reported)) return reported;
    for (auto const& address : addresses)
      {
        if (!linkLocal (address)) return address;
      }
    if (!reported.isEmpty ()) return reported;
    return addresses.isEmpty () ? QByteArray {} : addresses.first ();
  }

  bool same (ServiceRecord const& a, ServiceRecord const& b)
  {
    if (a.instance != b.instance || a.type != b.type || a.domain != b.domain
        || a.interfaceIndex != b.interfaceIndex || a.host != b.host || a.port != b.port
        || a.address != b.address || a.txt.size () != b.txt.size ()) return false;
    for (int index = 0; index < a.txt.size (); ++index)
      {
        auto const& one = a.txt.at (index);
        auto const& other = b.txt.at (index);
        // a null value and an empty one compare equal, and are not the same
        if (one != other || one.second.isNull () != other.second.isNull ()) return false;
      }
    return true;
  }

  QString withoutFinalDot (QString const& name)
  {
    return name.endsWith (QLatin1Char {'.'}) ? name.chopped (1) : name;
  }

  // A name as the DNS compares it: the case of the letters A to Z does not
  // count, nor does a final dot.
  QString folded (QString const& name)
  {
    auto text = withoutFinalDot (name);
    for (auto& character : text)
      {
        if (character >= QLatin1Char {'A'} && character <= QLatin1Char {'Z'}) character = character.toLower ();
      }
    return text;
  }

  bool sameName (QString const& a, wchar_t const * b)
  {
    return b && folded (a) == folded (QString::fromWCharArray (b));
  }

  // One instance in an answer to the browse.
  struct Report
  {
    QString name;               // the full name
    bool gone {false};
    bool announced {false};     // txt is there
    bool complete {false};      // and host and port too: an instance to report
    QByteArray host;
    quint16 port {0};
    QList<QByteArray> addresses;  // IPv4, the host's; none when the answer has none
    Txt txt;
  };

  // What an answer to the browse says, instance by instance. Most answers
  // bring, with the name of an instance, its SRV record, its TXT record and
  // an address of its host; some bring the name alone, and the host of an
  // instance may have no IPv4 address at all. A record with a lifetime of 0
  // is one that is being withdrawn: the name is then gone, and anything else
  // is as good as not there.
  std::vector<Report> read (DNS_RECORDW const * first)
  {
    std::vector<Report> reports;
    for (auto const * record = first; record; record = record->pNext)
      {
        if (DNS_TYPE_PTR != record->wType || !record->Data.PTR.pNameHost) continue;
        Report report;
        report.name = QString::fromWCharArray (record->Data.PTR.pNameHost);
        report.gone = !record->dwTtl;
        QString host;
        for (auto const * other = first; other && !report.gone; other = other->pNext)
          {
            if (!other->dwTtl || !sameName (report.name, other->pName)) continue;
            if (DNS_TYPE_TEXT == other->wType && !report.announced)
              {
                report.announced = true;
                for (DWORD index = 0; index < other->Data.TXT.dwStringCount; ++index)
                  {
                    if (other->Data.TXT.pStringArray[index]) appendTxt (report.txt, other->Data.TXT.pStringArray[index]);
                  }
              }
            else if (DNS_TYPE_SRV == other->wType && host.isEmpty () && other->Data.SRV.pNameTarget)
              {
                host = QString::fromWCharArray (other->Data.SRV.pNameTarget);
                report.host = host.toUtf8 ();
                report.port = other->Data.SRV.wPort;
              }
          }
        for (auto const * other = first; other && !host.isEmpty (); other = other->pNext)
          {
            if (DNS_TYPE_A != other->wType || !other->dwTtl || !other->Data.A.IpAddress
                || !sameName (host, other->pName)) continue;
            report.addresses.append (dotted (&other->Data.A.IpAddress));
          }
        report.complete = report.announced && !host.isEmpty ();
        reports.push_back (report);
      }
    return reports;
  }

  // What an answer to a resolve says; false when it says nothing.
  bool read (quint32 status, DNS_SERVICE_INSTANCE const * instance, ServiceRecord& answer)
  {
    if (ERROR_SUCCESS != status || !instance || !instance->pszHostName) return false;
    answer.host = utf8 (instance->pszHostName);
    answer.port = instance->wPort;
    if (instance->ip4Address && *instance->ip4Address) answer.address = dotted (instance->ip4Address);
    for (DWORD index = 0; instance->keys && index < instance->dwPropertyCount; ++index)
      {
        if (!instance->keys[index] || !instance->keys[index][0]) continue;
        auto const * const value = instance->values ? instance->values[index] : nullptr;
        answer.txt.append ({utf8 (instance->keys[index])
                            , !value ? QByteArray {} : !value[0] ? QByteArray {""} : utf8 (value)});
      }
    return true;
  }

  // For the log, so not translated.
  QString errorText (char const * function, quint32 status)
  {
    return QStringLiteral ("%1 error %2").arg (QLatin1String {function}).arg (status);
  }
}

// The browse and the resolves of one start. Each function below that emits a
// signal does so as the last thing it does: the receiver may stop, restart or
// delete the browser, and this object goes with each of them.
struct ServiceBrowserWindows::Requests final
{
  struct Request
  {
    quintptr number {0};          // what Windows hands back
    std::wstring name;            // what was asked for
    QString key;                  // a resolve: the instance it is for, as in shown
    DNS_SERVICE_CANCEL handle {};  // to cancel it with
    bool asked {false};           // Windows has the request
    ServiceRecord record;         // a resolve: as far as the browse knows it
    bool announced {false};       // a resolve: record.txt is the TXT record as it was announced
  };

  Requests (ServiceBrowserWindows * owner, QString const& type);
  ~Requests () {cancel ();}
  Requests (Requests const&) = delete;
  Requests& operator = (Requests const&) = delete;

  DNS_STATUS open ();
  void cancel ();
  void release (std::vector<std::unique_ptr<Request>>::iterator);
  void reported (quintptr number, Report const&);
  void resolved (quintptr number, bool answered, ServiceRecord const& answer);
  void show (QString const& name, ServiceRecord const&);
  void failed (quintptr number, quint32 status);

  static void pass (quintptr number, quint32 status, std::vector<Report> const&);
  static void pass (quintptr number, bool answered, ServiceRecord const& answer);

  static VOID WINAPI browseAnswer (DWORD status, PVOID context, PDNS_RECORD records);
  static VOID WINAPI resolveAnswer (DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance);

  ServiceBrowserWindows * const owner;
  QByteArray const type;
  QString const suffix;         // what follows the instance in a folded full name
  Request browse;
  std::vector<std::unique_ptr<Request>> resolves;  // the oldest first
  std::map<QString, ServiceRecord> shown;          // by folded full name: what serviceFound said last
};

ServiceBrowserWindows::Requests::Requests (ServiceBrowserWindows * owner, QString const& type)
  : owner {owner}
  , type {withoutFinalDot (type).toUtf8 ()}
  , suffix {folded (QLatin1Char {'.'} + withoutFinalDot (type) + QStringLiteral (".local"))}
{
}

DNS_STATUS ServiceBrowserWindows::Requests::open ()
{
  browse.name = (QString::fromUtf8 (type) + QStringLiteral (".local")).toStdWString ();
  browse.number = pending ().add (owner);  // before Windows can answer

  DNS_SERVICE_BROWSE_REQUEST request {};
  request.Version = DNS_QUERY_REQUEST_VERSION1;
  request.InterfaceIndex = 0;   // all of them
  request.QueryName = browse.name.c_str ();
  request.pBrowseCallback = browseAnswer;
  request.pQueryContext = reinterpret_cast<PVOID> (browse.number);
  auto const status = functions ().browse (&request, &browse.handle);
  browse.asked = DNS_REQUEST_PENDING == status;
  return status;
}

// First no answer finds this browser any more, then Windows is told to stop.
// Windows is never called with the lock held: a cancel waits for the answers
// that are being handled, and hands in one more itself.
void ServiceBrowserWindows::Requests::cancel ()
{
  {
    auto& table = pending ();
    std::lock_guard<std::mutex> hold {table.lock};
    table.owners.erase (browse.number);
    for (auto const& resolve : resolves)
      {
        table.owners.erase (resolve->number);
      }
  }
  if (browse.asked)
    {
      functions ().cancelBrowse (&browse.handle);
      browse.asked = false;
    }
  browse.number = 0;
  while (!resolves.empty ())
    {
      release (resolves.end () - 1);
    }
  shown.clear ();
}

// Ends one resolve. Windows keeps what belongs to a resolve until it is
// cancelled, also when it was answered.
void ServiceBrowserWindows::Requests::release (std::vector<std::unique_ptr<Request>>::iterator resolve)
{
  pending ().remove ((*resolve)->number);
  if ((*resolve)->asked)
    {
      // counted as given back only when Windows took the cancel
      if (ERROR_SUCCESS == functions ().cancelResolve (&(*resolve)->handle)) --resolvesHeld;
    }
  resolves.erase (resolve);
}

// An answer to the browse that has the host, the port and the TXT record of
// an instance is what is reported, and Windows is asked for nothing more.
// That is also the only way to an instance with a dot in its name that
// another system announces: Windows takes a name as text and cannot be told
// that such a dot ends no label, so a resolve of it may stay without an
// answer. Only an instance that is not known yet and whose answer lacks one
// of the three is resolved.
//
// An error in starting a resolve or in its answer concerns this one instance:
// it is not reported, and browsing goes on.
void ServiceBrowserWindows::Requests::reported (quintptr number, Report const& report)
{
  if (!number || number != browse.number) return;  // an answer to an earlier browse

  // "<instance>.<type>.local", perhaps with a final dot. Windows does not
  // escape a dot or anything else in the instance: it is all that stands
  // before the type. An instance is known by its name as the DNS compares
  // names, so that a withdrawal finds it however its letters are written.
  auto const name = folded (report.name);
  if (name.size () <= suffix.size () || !name.endsWith (suffix)) return;  // not an instance of this type
  auto const instance = report.name.left (name.size () - suffix.size ());

  auto const resolve = std::find_if (resolves.begin (), resolves.end (), [&name] (auto const& candidate) {
      return candidate->key == name;
    });
  auto const known = shown.find (name);
  if (report.gone)
    {
      if (resolve != resolves.end ()) release (resolve);
      if (known != shown.end ())
        {
          auto const id = known->second.id ();
          shown.erase (known);
          Q_EMIT owner->serviceLost (id, 0);
        }
      return;
    }

  ServiceRecord record;
  record.instance = instance.toUtf8 ();
  record.type = type;
  record.domain = QByteArrayLiteral ("local.");
  record.txt = report.txt;
  if (report.complete)
    {
      // what a resolve of an earlier answer would still say is older than this
      if (resolve != resolves.end ()) release (resolve);
      record.host = report.host;
      record.port = report.port;
      // An instance whose host has no IPv4 address is reported without one,
      // and again when an answer brings one. The address of another host is
      // not kept.
      record.address = chosen (known != shown.end () && known->second.host == record.host
                               ? known->second.address : QByteArray {}, report.addresses);
      show (name, record);
      return;
    }

  // An answer that lacks one of the three is not used for an instance that
  // was reported: what changes about it comes with an answer that has the
  // three. That also puts right a record that was reported from a resolve,
  // with TXT data that is not exact. To resolve the instance again would put
  // such data over the announced.
  if (known != shown.end ()) return;

  if (resolve != resolves.end ())
    {
      // at most one resolve at a time for an instance
      if (report.announced)
        {
          (*resolve)->record.txt = report.txt;
          (*resolve)->announced = true;
        }
      return;
    }

  // A resolve may stay without an answer: its instance went without a word,
  // or was never there, or has a dot in its name (above). The oldest one
  // makes room when there are too many.
  if (resolves.size () >= maximumResolves) release (resolves.begin ());

  resolves.push_back (std::make_unique<Request> ());
  auto& request = *resolves.back ();
  request.name = report.name.toStdWString ();
  request.key = name;
  request.record = record;
  request.announced = report.announced;
  request.number = pending ().add (owner);  // before Windows can answer

  DNS_SERVICE_RESOLVE_REQUEST ask {};
  ask.Version = DNS_QUERY_REQUEST_VERSION1;
  ask.InterfaceIndex = 0;
  ask.QueryName = request.name.data ();
  ask.pResolveCompletionCallback = resolveAnswer;
  ask.pQueryContext = reinterpret_cast<PVOID> (request.number);
  request.asked = DNS_REQUEST_PENDING == functions ().resolve (&ask, &request.handle);
  if (request.asked)
    {
      ++resolvesHeld;
    }
  else
    {
      release (resolves.end () - 1);
    }
}

void ServiceBrowserWindows::Requests::resolved (quintptr number, bool answered, ServiceRecord const& answer)
{
  auto const resolve = std::find_if (resolves.begin (), resolves.end (), [number] (auto const& candidate) {
      return candidate->number == number;
    });
  if (resolve == resolves.end ()) return;  // an answer to an earlier request
  auto const name = (*resolve)->key;
  auto record = (*resolve)->record;
  auto const announced = (*resolve)->announced;
  release (resolve);            // one answer is all there is
  if (!answered) return;

  record.host = answer.host;
  record.port = answer.port;
  record.address = answer.address;
  // In the TXT data of a resolve Windows cuts a value at a second '=' and
  // does not tell a key without '=' from one with an empty value. So the
  // announced TXT record is preferred; without one the record is reported
  // with what the resolve says, until an answer to the browse has it exact.
  if (!announced) record.txt = answer.txt;
  show (name, record);
}

// Passes an instance on when it is new or something about it changed.
void ServiceBrowserWindows::Requests::show (QString const& name, ServiceRecord const& record)
{
  auto const known = shown.find (name);
  if (known != shown.end ())
    {
      if (same (known->second, record)) return;  // nothing new
      known->second = record;
    }
  else
    {
      if (shown.size () >= maximumInstances) return;
      shown.emplace (name, record);
    }
  Q_EMIT owner->serviceFound (record);
}

void ServiceBrowserWindows::Requests::failed (quintptr number, quint32 status)
{
  if (!number || number != browse.number) return;
  owner->fail (errorText ("DnsServiceBrowse", status));
}

// On a thread of Windows, or on the browser's own while it cancels. Whatever
// becomes of the answer, what it points to is copied and freed here.
VOID WINAPI ServiceBrowserWindows::Requests::browseAnswer (DWORD status, PVOID context, PDNS_RECORD records)
{
  // the strings are wide ones, whatever the program is compiled for
  auto const reports = read (reinterpret_cast<DNS_RECORDW const *> (records));
  if (records) functions ().freeRecords (records, DnsFreeRecordList);
  pass (reinterpret_cast<quintptr> (context), status, reports);
}

// The news of an answer to the browse, on its way to the browser's thread;
// from any thread.
void ServiceBrowserWindows::Requests::pass (quintptr number, quint32 status, std::vector<Report> const& reports)
{
  auto& table = pending ();
  std::lock_guard<std::mutex> hold {table.lock};
  auto const entry = table.owners.find (number);
  if (entry == table.owners.end ()) return;  // stopped, or deleted
  auto * const owner = entry->second;
  if (ERROR_SUCCESS != status)
    {
      QMetaObject::invokeMethod (owner, [owner, number, status] {
          if (owner->requests_) owner->requests_->failed (number, status);
        }, Qt::QueuedConnection);
      return;
    }
  for (auto const& report : reports)
    {
      QMetaObject::invokeMethod (owner, [owner, number, report] {
          if (owner->requests_) owner->requests_->reported (number, report);
        }, Qt::QueuedConnection);
    }
}

// On a thread of Windows, or on the browser's own while it cancels; once for
// a request.
VOID WINAPI ServiceBrowserWindows::Requests::resolveAnswer (DWORD status, PVOID context
                                                            , PDNS_SERVICE_INSTANCE instance)
{
  ServiceRecord answer;
  auto const answered = read (status, instance, answer);
  if (instance) functions ().freeInstance (instance);
  pass (reinterpret_cast<quintptr> (context), answered, answer);
}

// The news of an answer to a resolve, on its way to the browser's thread;
// from any thread.
void ServiceBrowserWindows::Requests::pass (quintptr number, bool answered, ServiceRecord const& answer)
{
  auto& table = pending ();
  std::lock_guard<std::mutex> hold {table.lock};
  auto const entry = table.owners.find (number);
  if (entry == table.owners.end ()) return;  // cancelled, stopped, or deleted
  auto * const owner = entry->second;
  QMetaObject::invokeMethod (owner, [owner, number, answered, answer] {
      if (owner->requests_) owner->requests_->resolved (number, answered, answer);
    }, Qt::QueuedConnection);
}

ServiceBrowserWindows::ServiceBrowserWindows (QObject * parent)
  : ServiceBrowser {parent}
{
}

ServiceBrowserWindows::~ServiceBrowserWindows ()
{
  stop ();
}

bool ServiceBrowserWindows::available ()
{
  return functions ().complete;
}

void ServiceBrowserWindows::start (QString const& type)
{
  if (requests_ && type == type_)
    {
      return;
    }
  stop ();

  if (!available ())
    {
      Q_EMIT failed (QStringLiteral ("dnsapi.dll of this Windows has no DNS-SD functions"));
      return;
    }
  type_ = type;
  requests_ = std::make_unique<Requests> (this, type);
  auto const status = requests_->open ();
  if (DNS_REQUEST_PENDING != status)
    {
      fail (errorText ("DnsServiceBrowse", static_cast<quint32> (status)));
    }
}

void ServiceBrowserWindows::stop ()
{
  // emptied first: what is cancelled here must not be found again
  auto const requests = std::move (requests_);
  if (requests)
    {
      requests->cancel ();
    }
}

void ServiceBrowserWindows::browseAnswered (quint32 status, void const * records)
{
  if (!requests_) return;
  Requests::pass (requests_->browse.number, status, read (static_cast<DNS_RECORDW const *> (records)));
}

void ServiceBrowserWindows::resolveAnswered (QString const& name, quint32 status, void const * instance)
{
  if (!requests_) return;
  auto const key = folded (name);
  for (auto const& resolve : requests_->resolves)
    {
      if (resolve->key != key) continue;
      ServiceRecord answer;
      auto const answered = read (status, static_cast<DNS_SERVICE_INSTANCE const *> (instance), answer);
      Requests::pass (resolve->number, answered, answer);
      return;
    }
}

int ServiceBrowserWindows::resolvesWithWindows ()
{
  return resolvesHeld;
}

void ServiceBrowserWindows::fail (QString const& reason)
{
  stop ();
  Q_EMIT failed (reason);
}
