// SPDX-License-Identifier: GPL-3.0-or-later
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <windns.h>

#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include <QCoreApplication>
#include <QPointer>
#include <QSemaphore>
#include <QSignalSpy>
#include <QtTest>

#include "Network/ServiceBrowserWindows.hpp"

// missing in older headers
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace
{
  using Txt = QList<QPair<QByteArray, QByteArray>>;

  char const * const serviceType {"_wsjtx-test._tcp"};
  constexpr quint16 servicePort {46830};
  // a type that nobody announces, for answers that the test makes up
  char const * const madeUpType {"_wsjtx-made-up._tcp"};

  // The functions of dnsapi.dll that announce a service, looked up at run time
  // as the browser looks up its own: nothing is linked for them.
  struct Announcer
  {
    decltype (&::DnsServiceConstructInstance) construct {nullptr};
    decltype (&::DnsServiceFreeInstance) release {nullptr};
    decltype (&::DnsServiceRegister) announce {nullptr};
    decltype (&::DnsServiceDeRegister) withdraw {nullptr};

    bool complete () const {return construct && release && announce && withdraw;}
  };

  template<typename Function>
  void find (HMODULE library, char const * name, Function& function)
  {
    // by way of void (*) (), which the compiler lets become any function pointer
    function = reinterpret_cast<Function> (reinterpret_cast<void (*) ()> (GetProcAddress (library, name)));
  }

  Announcer const& announcer ()
  {
    static Announcer const functions = [] {
      Announcer found;
      if (auto const library = LoadLibraryExW (L"dnsapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        {
          find (library, "DnsServiceConstructInstance", found.construct);
          find (library, "DnsServiceFreeInstance", found.release);
          find (library, "DnsServiceRegister", found.announce);
          find (library, "DnsServiceDeRegister", found.withdraw);
        }
      return found;
    } ();
    return functions;
  }

  // What Windows says to one request, on a thread of its own. An answer that
  // did not come in time can still come, so such an object is never deleted.
  struct Answer
  {
    QSemaphore done;
    DWORD status {ERROR_TIMEOUT};
    PDNS_SERVICE_INSTANCE instance {nullptr};  // to be released

    static VOID WINAPI arrived (DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance)
    {
      auto * const answer = static_cast<Answer *> (context);
      answer->status = status;
      answer->instance = instance;
      answer->done.release ();  // the last use of the answer here
    }

    bool wait (int milliseconds) {return done.tryAcquire (1, milliseconds);}
  };

  // A service of this machine, announced on its networks: Windows has no
  // interface that only this machine sees. It is withdrawn with the object.
  class Registration final
  {
  public:
    // With a host of its own the service is on a host that has an IPv6
    // address alone, one of those that are set aside for examples.
    explicit Registration (QByteArray const& name, QString const& hostOfItsOwn = QString {})
    {
      auto const& functions = announcer ();
      if (!functions.complete ())
        {
          status_ = ERROR_PROC_NOT_FOUND;
          return;
        }

      WCHAR host[256 + 6];      // and ".local"
      DWORD hostSize {256};
      if (!GetComputerNameExW (ComputerNameDnsHostname, host, &hostSize))
        {
          status_ = GetLastError ();
          return;
        }
      auto const hostName = hostOfItsOwn.isEmpty () ? std::wstring {host} + L".local" : hostOfItsOwn.toStdWString ();
      IP6_ADDRESS address {};
      unsigned char const example[] {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};  // 2001:db8::1
      std::memcpy (&address, example, sizeof example);
      auto const fullName = (QString::fromUtf8 (name) + QLatin1Char ('.') + QLatin1String (serviceType)
                             + QLatin1String (".local")).toStdWString ();
      PCWSTR keys[] {L"txtvers", L"empty", L"eq", L"flag"};
      // Windows announces a key without a value (a null pointer here) and a
      // key with an empty value alike, as a key without '='. So "empty=" is
      // something that this test cannot announce.
      PCWSTR values[] {L"1", L"", L"a=b", nullptr};
      asked_ = functions.construct (fullName.c_str (), hostName.c_str (), nullptr
                                    , hostOfItsOwn.isEmpty () ? nullptr : &address, servicePort
                                    , 0, 0, sizeof keys / sizeof keys[0], keys, values);
      if (!asked_)
        {
          status_ = GetLastError ();
          return;
        }

      request_.Version = DNS_QUERY_REQUEST_VERSION1;
      request_.InterfaceIndex = 0;
      request_.pServiceInstance = asked_;
      request_.pRegisterCompletionCallback = Answer::arrived;
      request_.pQueryContext = registered_;
      request_.unicastEnabled = FALSE;
      status_ = functions.announce (&request_, &cancel_);
      if (DNS_REQUEST_PENDING != status_)
        {
          return;               // no answer follows a refusal
        }
      if (!registered_->wait (5000))
        {
          status_ = ERROR_TIMEOUT;
          unanswered_ = true;
          return;
        }
      status_ = registered_->status;
      announced_ = ERROR_SUCCESS == status_;
    }
    ~Registration ()
    {
      withdraw ();
      if (unanswered_) return;  // Windows may still use all of it
      if (registered_ && registered_->instance) announcer ().release (registered_->instance);
      if (asked_) announcer ().release (asked_);
      delete registered_;
    }
    Registration (Registration const&) = delete;
    Registration& operator = (Registration const&) = delete;

    bool ok () const {return announced_;}
    DWORD status () const {return status_;}
    void withdraw ()
    {
      if (!announced_) return;
      announced_ = false;
      // Windows withdraws by name, and may have given the service another one.
      if (registered_->instance) request_.pServiceInstance = registered_->instance;
      auto * const withdrawn = new Answer;
      request_.pQueryContext = withdrawn;
      if (DNS_REQUEST_PENDING != announcer ().withdraw (&request_, nullptr))
        {
          delete withdrawn;
          return;
        }
      if (withdrawn->wait (5000))
        {
          if (withdrawn->instance) announcer ().release (withdrawn->instance);
          delete withdrawn;
        }
      else
        {
          unanswered_ = true;
        }
    }

  private:
    DNS_SERVICE_REGISTER_REQUEST request_ {};
    DNS_SERVICE_CANCEL cancel_ {};
    PDNS_SERVICE_INSTANCE asked_ {nullptr};  // the service as asked for
    Answer * registered_ {new Answer};       // the service as Windows named it
    DWORD status_ {ERROR_SUCCESS};
    bool announced_ {false};
    bool unanswered_ {false};                // an answer can still come: nothing is released
  };

  // Spaces and a letter outside ASCII. Other runs of this test may be
  // announcing on the same network, so every name has the process id and only
  // reports of that name count.
  QByteArray uniqueName (char const * suffix)
  {
    return "wsjtx t\xc3\xa9" "st " + QByteArray::number (QCoreApplication::applicationPid ()) + ' ' + suffix;
  }

  // The IPv4 addresses of this machine in dotted decimal; none when Windows
  // does not tell. The function is looked up at run time, as the others are.
  QList<QByteArray> ownAddresses ()
  {
    QList<QByteArray> addresses;
    decltype (&::GetAdaptersAddresses) adapters {nullptr};
    if (auto const library = LoadLibraryExW (L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
      {
        find (library, "GetAdaptersAddresses", adapters);
      }
    if (!adapters) return addresses;

    std::vector<IP_ADAPTER_ADDRESSES> list (64);  // its first entries, and room for what they point to
    auto size = static_cast<ULONG> (list.size () * sizeof list[0]);
    ULONG const flags {GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER};
    auto status = adapters (AF_INET, flags, nullptr, list.data (), &size);
    if (ERROR_BUFFER_OVERFLOW == status)
      {
        list.resize (size / sizeof list[0] + 1);
        size = static_cast<ULONG> (list.size () * sizeof list[0]);
        status = adapters (AF_INET, flags, nullptr, list.data (), &size);
      }
    if (NO_ERROR != status) return addresses;
    for (auto const * adapter = list.data (); adapter; adapter = adapter->Next)
      {
        for (auto const * unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next)
          {
            auto const * const socket = unicast->Address.lpSockaddr;
            if (!socket || AF_INET != socket->sa_family) continue;
            auto const * const byte = reinterpret_cast<unsigned char const *> (
              &reinterpret_cast<sockaddr_in const *> (socket)->sin_addr);
            addresses << QByteArray::number (byte[0]) + '.' + QByteArray::number (byte[1]) + '.'
              + QByteArray::number (byte[2]) + '.' + QByteArray::number (byte[3]);
          }
      }
    return addresses;
  }

  // four numbers up to 255 with dots between them, and not all of them 0
  bool isIpv4Address (QByteArray const& text)
  {
    auto const parts = text.split ('.');
    if (4 != parts.size ()) return false;
    unsigned sum {0};
    for (auto const& part : parts)
      {
        bool ok {false};
        auto const number = part.toUInt (&ok);
        if (!ok || number > 255 || part != QByteArray::number (number)) return false;
        sum += number;
      }
    return sum;
  }

  // An answer to a browse as Windows hands it in: a list of records, here
  // made by hand. The names are those of the DNS, written as Windows writes
  // them: nothing in them is escaped.
  class Records final
  {
  public:
    // "<instance>.<type>.local" is there, or goes with a lifetime of 0
    Records& instance (QString const& name, char const * type, DWORD lifetime = 120)
    {
      auto * const record = add (DNS_TYPE_PTR, QLatin1String {type} + QStringLiteral (".local"), lifetime, 0);
      record->Data.PTR.pNameHost = text (fullName (name, type));
      return *this;
    }

    Records& server (QString const& owner, QString const& host, quint16 port, DWORD lifetime = 120)
    {
      auto * const record = add (DNS_TYPE_SRV, owner, lifetime, 0);
      record->Data.SRV.pNameTarget = text (host);
      record->Data.SRV.wPort = port;
      return *this;
    }

    Records& strings (QString const& owner, QStringList const& all, DWORD lifetime = 4500)
    {
      auto * const record = add (DNS_TYPE_TEXT, owner, lifetime, all.size ());
      record->Data.TXT.dwStringCount = static_cast<DWORD> (all.size ());
      for (int index = 0; index < all.size (); ++index)
        {
          record->Data.TXT.pStringArray[index] = text (all.at (index));
        }
      return *this;
    }

    Records& address (QString const& host, unsigned char a, unsigned char b, unsigned char c, unsigned char d
                      , DWORD lifetime = 120)
    {
      auto * const record = add (DNS_TYPE_A, host, lifetime, 0);
      unsigned char const bytes[] {a, b, c, d};  // in the order of the network
      std::memcpy (&record->Data.A.IpAddress, bytes, sizeof bytes);
      return *this;
    }

    static QString fullName (QString const& name, char const * type)
    {
      return name + QLatin1Char {'.'} + QLatin1String {type} + QStringLiteral (".local");
    }

    DNS_RECORDW const * list () const {return records_.empty () ? nullptr : records_.front ().get ();}

  private:
    struct Release
    {
      void operator () (DNS_RECORDW * record) const {std::free (record);}
    };

    // room for the strings of a TXT record behind the record itself
    DNS_RECORDW * add (WORD type, QString const& owner, DWORD lifetime, int strings)
    {
      auto * const record = static_cast<DNS_RECORDW *> (
        std::calloc (1, sizeof (DNS_RECORDW) + static_cast<std::size_t> (strings) * sizeof (PWSTR)));
      if (!records_.empty ()) records_.back ()->pNext = record;
      records_.emplace_back (record);
      record->pName = text (owner);
      record->wType = type;
      record->dwTtl = lifetime;
      return record;
    }

    PWSTR text (QString const& string)
    {
      texts_.push_back (string.toStdWString ());
      return &texts_.back ()[0];
    }

    std::vector<std::unique_ptr<DNS_RECORDW, Release>> records_;
    std::deque<std::wstring> texts_;  // a deque leaves its strings where they are
  };

  // An answer to a resolve as Windows hands it in, made by hand: a host, a
  // port, an IPv4 address and the keys and values of the TXT data.
  class Instance final
  {
  public:
    Instance (QString const& host, quint16 port, unsigned char a, unsigned char b, unsigned char c, unsigned char d
              , QList<QPair<QString, QString>> const& pairs)
      : host_ {host.toStdWString ()}
    {
      unsigned char const bytes[] {a, b, c, d};  // in the order of the network
      std::memcpy (&address_, bytes, sizeof bytes);
      for (auto const& pair : pairs)
        {
          keyTexts_.push_back (pair.first.toStdWString ());
          valueTexts_.push_back (pair.second.toStdWString ());
        }
      for (std::size_t index = 0; index < keyTexts_.size (); ++index)
        {
          keys_.push_back (&keyTexts_[index][0]);
          values_.push_back (&valueTexts_[index][0]);
        }
      instance_.pszHostName = &host_[0];
      instance_.ip4Address = &address_;
      instance_.wPort = port;
      instance_.dwPropertyCount = static_cast<DWORD> (keys_.size ());
      instance_.keys = keys_.data ();
      instance_.values = values_.data ();
    }
    Instance (Instance const&) = delete;
    Instance& operator = (Instance const&) = delete;

    DNS_SERVICE_INSTANCE const * get () const {return &instance_;}

  private:
    std::wstring host_;
    IP4_ADDRESS address_ {0};
    std::vector<std::wstring> keyTexts_;
    std::vector<std::wstring> valueTexts_;
    std::vector<PWSTR> keys_;
    std::vector<PWSTR> values_;
    DNS_SERVICE_INSTANCE instance_ {};
  };

  // The same name to the DNS, which does not tell "a" to "z" from "A" to "Z"
  // and tells all other letters apart.
  QString inCapitals (QString name)
  {
    for (auto& character : name)
      {
        if (character >= QLatin1Char {'a'} && character <= QLatin1Char {'z'}) character = character.toUpper ();
      }
    return name;
  }

  // as == of the lists, and a value that is not there is not an empty one
  bool sameTxt (Txt const& a, Txt const& b)
  {
    if (a != b) return false;
    for (int index = 0; index < a.size (); ++index)
      {
        if (a.at (index).second.isNull () != b.at (index).second.isNull ()) return false;
      }
    return true;
  }

  QList<ServiceRecord> foundRecords (QSignalSpy const& spy, QByteArray const& name)
  {
    QList<ServiceRecord> records;
    for (auto const& arguments : spy)
      {
        auto const record = arguments.at (0).value<ServiceRecord> ();
        if (record.instance == name) records << record;
      }
    return records;
  }

  bool lost (QSignalSpy const& spy, ServiceRecord const& record)
  {
    for (auto const& arguments : spy)
      {
        if (arguments.at (0).toByteArray () == record.id ()
            && arguments.at (1).toUInt () == record.interfaceIndex) return true;
      }
    return false;
  }
}

class TestServiceBrowserWindows final
  : public QObject
{
  Q_OBJECT

private:
  // As if Windows had answered the browse of this browser.
  static void hand (ServiceBrowserWindows& browser, Records const& records, DWORD status = ERROR_SUCCESS)
  {
    browser.browseAnswered (status, records.list ());
  }

  // An answer with the name of an instance and nothing else, as Windows gives
  // some from what it remembers.
  static void handNameAlone (ServiceBrowserWindows& browser, QByteArray const& name)
  {
    Records alone;
    alone.instance (QString::fromUtf8 (name), serviceType);
    hand (browser, alone);
  }

  // As if Windows had answered the resolve that this browser has under way
  // for an instance.
  static void handResolved (ServiceBrowserWindows& browser, QString const& fullName, Instance const& instance
                            , DWORD status = ERROR_SUCCESS)
  {
    browser.resolveAnswered (fullName, status, instance.get ());
  }

  // the resolves that Windows was given and has not been told to cancel
  static int held ()
  {
    return ServiceBrowserWindows::resolvesWithWindows ();
  }

  // A machine that cannot announce a service cannot run any of this.
  Q_SLOT void initTestCase ()
  {
    qRegisterMetaType<ServiceRecord> ();
    if (!ServiceBrowserWindows::available ())
      {
        QSKIP ("This Windows has no DNS-SD functions in dnsapi.dll.");
      }
    Registration trial {uniqueName ("trial")};
    if (!trial.ok ())
      {
        QSKIP (qPrintable (QStringLiteral ("Windows does not announce a service here (status %1).")
                           .arg (trial.status ())));
      }
  }

  Q_SLOT void findsAndLosesAService ()
  {
    auto const name = uniqueName ("found");
    Registration service {name};
    QVERIFY (service.ok ());
    // Windows makes two labels of a name with a dot in it, where other
    // systems announce one label. Such a service is found under its name, and
    // Windows does not tell a browse when it goes: so that is asked of the
    // other name.
    auto const dotted = uniqueName ("with.a dot");
    Registration dottedService {dotted};
    QVERIFY (dottedService.ok ());

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);

    // The TXT record as it was announced: a value is not cut at its '=', and
    // a key without '=' has no value. The first report may lack it.
    Txt const announced {{"txtvers", "1"}, {"empty", QByteArray {}}, {"eq", "a=b"}, {"flag", QByteArray {}}};
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty ()
                              && sameTxt (foundRecords (found, name).last ().txt, announced), 10000);
    auto const reports = foundRecords (found, name).size ();
    auto const record = foundRecords (found, name).last ();
    QCOMPARE (record.instance, name);
    QCOMPARE (record.type, QByteArray {serviceType});
    QCOMPARE (record.domain, QByteArray {"local."});
    QCOMPARE (record.interfaceIndex, 0u);
    QCOMPARE (record.port, servicePort);
    QVERIFY (!record.host.isEmpty ());
    QVERIFY (record.txt.at (1).second.isNull ());
    QVERIFY (record.txt.at (3).second.isNull ());
    // the service was announced with this machine's name: the address is one of its own
    QVERIFY2 (isIpv4Address (record.address), record.address.constData ());
    auto const own = ownAddresses ();
    if (!own.isEmpty ())
      {
        QVERIFY2 (own.contains (record.address), (record.address + " is not one of " + own.join (' ')).constData ());
      }
    QVERIFY (!lost (gone, record));

    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, dotted).isEmpty (), 10000);
    QCOMPARE (foundRecords (found, dotted).first ().instance, dotted);
    QCOMPARE (foundRecords (found, dotted).first ().port, servicePort);

    // Windows goes on answering, at about 1, 3 and 7 s, and some answers
    // have the name alone; four such are handed in here. What Windows says
    // when it is asked to resolve has the value of "eq" cut and an empty
    // value for "flag": none of that may take the place of the announced.
    for (int repeat = 0; repeat < 4; ++repeat)
      {
        handNameAlone (browser, name);
        QTest::qWait (2000);
      }
    auto const later = foundRecords (found, name);
    for (int index = reports; index < later.size (); ++index)
      {
        QVERIFY2 (sameTxt (later.at (index).txt, announced)
                  , qPrintable (QStringLiteral ("report %1 of %2").arg (index + 1).arg (later.size ())));
      }
    QVERIFY (!lost (gone, record));

    service.withdraw ();
    QTRY_VERIFY_WITH_TIMEOUT (lost (gone, record), 15000);
    QCOMPARE (failed.size (), 0);
  }

  // Windows may still answer a cancelled request. Nothing of that may show.
  Q_SLOT void stopSilences ()
  {
    auto const name = uniqueName ("stop");
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    browser.stop ();
    QTest::qWait (2000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);

    // the service was there to be found, and a stopped browser starts again
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 10000);

    browser.stop ();
    found.clear ();
    gone.clear ();
    service.withdraw ();        // would be reported as lost
    Registration late {uniqueName ("late")};  // would be reported as found
    QVERIFY (late.ok ());
    QTest::qWait (2000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);
  }

  // A second start for the type that is being browsed is not a new browse: a
  // new browse would report again what the first has reported.
  Q_SLOT void startTwiceIsOneBrowse ()
  {
    auto const name = uniqueName ("twice");
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    // A first report may lack the announced TXT record and be followed by
    // one that has it; after that one nothing more is to come.
    Txt const announced {{"txtvers", "1"}, {"empty", QByteArray {}}, {"eq", "a=b"}, {"flag", QByteArray {}}};
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty ()
                              && sameTxt (foundRecords (found, name).last ().txt, announced), 10000);
    // and an instance that is handed in, so that not all hangs on when
    // Windows answers
    auto const handedIn = uniqueName ("twice handed in");
    auto const full = Records::fullName (QString::fromUtf8 (handedIn), serviceType);
    Records answer;
    answer.instance (QString::fromUtf8 (handedIn), serviceType).server (full, QStringLiteral ("Other-Host.local"), 4532)
      .strings (full, {QStringLiteral ("txtvers=1")}).address (QStringLiteral ("Other-Host.local"), 192, 0, 2, 7);
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (foundRecords (found, handedIn).size (), 1, 5000);
    auto const reports = foundRecords (found, name).size ();
    QVERIFY (reports <= 2);
    QTest::qWait (1500);        // Windows answers again after about a second
    QCOMPARE (foundRecords (found, name).size (), reports);

    // the second start, when all that is there has been reported
    browser.start (serviceType);
    hand (browser, answer);
    QTest::qWait (3000);        // a new browse is answered within a second
    auto const again = foundRecords (found, name).size () - reports;
    auto const handedInAgain = foundRecords (found, handedIn).size () - 1;
    QVERIFY2 (!again && !handedInAgain
              , qPrintable (QStringLiteral ("reported again after the second start: the service %1 times,"
                                            " the instance that was handed in %2 times")
                            .arg (again).arg (handedInAgain)));
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);

    // one stop ends it
    browser.stop ();
    found.clear ();
    gone.clear ();
    service.withdraw ();
    QTest::qWait (2000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);
  }

  // A receiver may stop, restart or delete the browser while it is being told
  // about a service.
  Q_SLOT void receiverMayStopRestartAndDelete ()
  {
    auto const name = uniqueName ("receiver");
    Registration service {name};
    QVERIFY (service.ok ());

    QPointer<ServiceBrowserWindows> browser {new ServiceBrowserWindows};
    int reports {0};
    connect (browser, &ServiceBrowser::serviceFound, this, [&] (ServiceRecord const& record) {
        if (record.instance != name) return;
        if (1 == ++reports)
          {
            browser->stop ();
            browser->start (serviceType);
          }
        else
          {
            delete browser;
          }
      });
    browser->start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!browser, 20000);
    QTest::qWait (2000);        // nothing may arrive for the deleted browser
    QCOMPARE (reports, 2);
  }

  // Windows answers on its own threads, also after the browser is gone.
  Q_SLOT void deleteWhileResolving ()
  {
    auto const name = uniqueName ("delete");
    Registration service {name};
    QVERIFY (service.ok ());

    for (int round = 0; round < 20; ++round)
      {
        auto * const browser = new ServiceBrowserWindows;
        QSignalSpy failed {browser, &ServiceBrowser::failed};
        browser->start (serviceType);
        handNameAlone (*browser, name);  // to be resolved
        // Every other round at once, before an answer can have come; the
        // others a little later each time, with requests under way.
        if (round % 2) QTest::qWait (5 * round);
        QCOMPARE (failed.size (), 0);
        delete browser;
        QTest::qWait (2000);
      }
  }

  // The cases below hand in answers of their own making, for a type that
  // nobody announces: what they ask of Windows gets no answer.

  // An answer with the host, the port, an address and the TXT record of an
  // instance is reported as it is. Nothing else finds an instance with a dot
  // in its name that another system announces: Windows does not resolve it.
  Q_SLOT void anAnswerWithEverythingIsReported ()
  {
    auto const name = QString::fromUtf8 (uniqueName ("Made.Up"));
    auto const full = Records::fullName (name, madeUpType);

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (madeUpType);

    // the names of the records in other letters than the instance's: they
    // are the same names to the DNS
    QStringList const strings {QStringLiteral ("txtvers=1"), QStringLiteral ("empty="), QStringLiteral ("eq=a=b")
                               , QStringLiteral ("flag"), QStringLiteral ("=no key")};
    Records answer;
    answer.instance (name, madeUpType).server (inCapitals (full), QStringLiteral ("Other-Host.local"), 4532)
      .strings (inCapitals (full), strings).address (QStringLiteral ("OTHER-HOST.LOCAL."), 192, 0, 2, 7);
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    auto const record = found.at (0).at (0).value<ServiceRecord> ();
    QCOMPARE (record.instance, name.toUtf8 ());  // with its dot, and nothing escaped
    QCOMPARE (record.type, QByteArray {madeUpType});
    QCOMPARE (record.domain, QByteArray {"local."});
    QCOMPARE (record.interfaceIndex, 0u);
    QCOMPARE (record.host, QByteArray {"Other-Host.local"});
    QCOMPARE (record.port, quint16 {4532});
    QCOMPARE (record.address, QByteArray {"192.0.2.7"});
    // "empty=" has an empty value and "flag" has none
    QVERIFY (sameTxt (record.txt, Txt {{"txtvers", "1"}, {"empty", QByteArray {""}}, {"eq", "a=b"}
                                        , {"flag", QByteArray {}}}));

    // the same again, and the name alone, say nothing new
    hand (browser, answer);
    Records alone;
    alone.instance (name, madeUpType);
    hand (browser, alone);
    QTest::qWait (500);
    QCOMPARE (found.size (), 1);

    // another port is news
    Records moved;
    moved.instance (name, madeUpType).server (full, QStringLiteral ("Other-Host.local"), 4533)
      .strings (full, strings).address (QStringLiteral ("Other-Host.local"), 192, 0, 2, 7);
    hand (browser, moved);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 2, 5000);
    QCOMPARE (found.at (1).at (0).value<ServiceRecord> ().port, quint16 {4533});
    QCOMPARE (found.at (1).at (0).value<ServiceRecord> ().id (), record.id ());

    // A lifetime of 0 withdraws it, under its name in whatever letters, once.
    Records withdrawn;
    withdrawn.instance (inCapitals (name), madeUpType, 0);
    hand (browser, withdrawn);
    QTRY_COMPARE_WITH_TIMEOUT (gone.size (), 1, 5000);
    QVERIFY (lost (gone, record));
    hand (browser, withdrawn);
    hand (browser, alone);      // and the name alone does not bring it back
    QTest::qWait (500);
    QCOMPARE (gone.size (), 1);
    QCOMPARE (found.size (), 2);

    // it can come again
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 3, 5000);
    QCOMPARE (failed.size (), 0);

    // and nothing is taken from a stopped browser
    browser.stop ();
    hand (browser, moved);
    QTest::qWait (500);
    QCOMPARE (found.size (), 3);
    QCOMPARE (gone.size (), 1);
  }

  // An answer that lacks the host and port or the TXT record is not reported:
  // Windows is asked for the rest, and here it does not answer.
  Q_SLOT void anAnswerWithPartsMissingIsNotReported ()
  {
    auto const name = QString::fromUtf8 (uniqueName ("parts"));
    auto const full = Records::fullName (name, madeUpType);
    auto const host = QStringLiteral ("Other-Host.local");
    QStringList const strings {QStringLiteral ("txtvers=1")};

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (madeUpType);

    Records noText;
    noText.instance (name, madeUpType).server (full, host, 4532).address (host, 192, 0, 2, 7);
    hand (browser, noText);
    Records noServer;
    noServer.instance (name, madeUpType).strings (full, strings).address (host, 192, 0, 2, 7);
    hand (browser, noServer);
    // records of another instance do not count
    Records others;
    others.instance (name, madeUpType).server (QLatin1Char {'x'} + full, host, 4532)
      .strings (QLatin1Char {'x'} + full, strings).address (host, 192, 0, 2, 7);
    hand (browser, others);
    // a record with a lifetime of 0 is being withdrawn
    Records leaving;
    leaving.instance (name, madeUpType).server (full, host, 4532, 0).strings (full, strings)
      .address (host, 192, 0, 2, 7);
    hand (browser, leaving);
    // an instance of another type is none of this browse
    Records otherType;
    otherType.instance (name, "_wsjtx-other._tcp")
      .server (Records::fullName (name, "_wsjtx-other._tcp"), host, 4532)
      .strings (Records::fullName (name, "_wsjtx-other._tcp"), strings).address (host, 192, 0, 2, 7);
    hand (browser, otherType);
    QTest::qWait (1500);
    QCOMPARE (found.size (), 0);

    // it was never reported, so its going is not reported either
    Records withdrawn;
    withdrawn.instance (name, madeUpType, 0);
    hand (browser, withdrawn);
    QTest::qWait (500);
    QCOMPARE (gone.size (), 0);

    // with everything there it is reported, whatever was asked before
    hand (browser, noText);
    Records answer;
    answer.instance (name, madeUpType).server (full, host, 4532).strings (full, strings).address (host, 192, 0, 2, 7);
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (found.at (0).at (0).value<ServiceRecord> ().instance, name.toUtf8 ());
    QCOMPARE (failed.size (), 0);
  }

  // The host of an instance may have no IPv4 address, or its address may come
  // later. The instance is reported all the same, and again with the address.
  Q_SLOT void anInstanceWithoutAnAddressIsReported ()
  {
    auto const name = QString::fromUtf8 (uniqueName ("no.address"));
    auto const full = Records::fullName (name, madeUpType);
    auto const host = QStringLiteral ("Other-Host.local");
    QStringList const strings {QStringLiteral ("txtvers=1")};

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (madeUpType);
    auto const last = [&found] {return found.last ().at (0).value<ServiceRecord> ();};

    Records noAddress;
    noAddress.instance (name, madeUpType).server (full, host, 4532).strings (full, strings);
    hand (browser, noAddress);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (last ().instance, name.toUtf8 ());
    QCOMPARE (last ().host, host.toUtf8 ());
    QCOMPARE (last ().port, quint16 {4532});
    QCOMPARE (last ().address, QByteArray {});
    QVERIFY (sameTxt (last ().txt, Txt {{"txtvers", "1"}}));
    QCOMPARE (held (), 0);      // and Windows is not asked to resolve it

    // the address of another host is not its address, and 0.0.0.0 is none
    Records otherHost;
    otherHost.instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
      .address (QStringLiteral ("Another-Host.local"), 192, 0, 2, 7);
    hand (browser, otherHost);
    Records nowhere;
    nowhere.instance (name, madeUpType).server (full, host, 4532).strings (full, strings).address (host, 0, 0, 0, 0);
    hand (browser, nowhere);
    QTest::qWait (500);
    QCOMPARE (found.size (), 1);

    // an address that comes later is news
    Records answer;
    answer.instance (name, madeUpType).server (full, host, 4532).strings (full, strings).address (host, 192, 0, 2, 7);
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 2, 5000);
    QCOMPARE (last ().address, QByteArray {"192.0.2.7"});
    QCOMPARE (last ().id (), found.at (0).at (0).value<ServiceRecord> ().id ());

    // and an answer without one does not take it away
    hand (browser, noAddress);
    hand (browser, nowhere);
    QTest::qWait (500);
    QCOMPARE (found.size (), 2);

    Records withdrawn;
    withdrawn.instance (name, madeUpType, 0);
    hand (browser, withdrawn);
    QTRY_COMPARE_WITH_TIMEOUT (gone.size (), 1, 5000);
    QCOMPARE (failed.size (), 0);
  }

  // The same with a service that Windows announces: its host has an IPv6
  // address alone.
  Q_SLOT void aServiceOnAHostWithoutAnIpv4AddressIsFound ()
  {
    auto const name = uniqueName ("ipv6 alone");
    auto const host = QStringLiteral ("wsjtx-test-%1.local").arg (QCoreApplication::applicationPid ());
    Registration service {name, host};
    QVERIFY (service.ok ());

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 10000);
    QTest::qWait (2000);        // Windows answers again after about a second
    for (auto const& record : foundRecords (found, name))
      {
        QCOMPARE (record.host, host.toUtf8 ());
        QCOMPARE (record.port, servicePort);
        QCOMPARE (record.address, QByteArray {});
      }
    QCOMPARE (failed.size (), 0);
  }

  // An address that a link gave itself (169.254.x.x) is the last choice, and
  // the only one that gives way to another.
  Q_SLOT void aLinkLocalAddressIsTheLastChoice ()
  {
    auto const host = QStringLiteral ("Other-Host.local");
    QStringList const strings {QStringLiteral ("txtvers=1")};

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (madeUpType);
    auto const last = [&found] {return found.last ().at (0).value<ServiceRecord> ();};

    // of several addresses in an answer
    auto const one = QString::fromUtf8 (uniqueName ("link 1"));
    auto const fullOne = Records::fullName (one, madeUpType);
    Records several;
    several.instance (one, madeUpType).server (fullOne, host, 4532).strings (fullOne, strings)
      .address (host, 169, 254, 1, 2).address (host, 192, 0, 2, 7).address (host, 198, 51, 100, 8);
    hand (browser, several);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (last ().address, QByteArray {"192.0.2.7"});

    // alone it is reported, and stays when another of its kind comes
    auto const two = QString::fromUtf8 (uniqueName ("link 2"));
    auto const fullTwo = Records::fullName (two, madeUpType);
    Records alone;
    alone.instance (two, madeUpType).server (fullTwo, host, 4532).strings (fullTwo, strings)
      .address (host, 169, 254, 1, 2);
    hand (browser, alone);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 2, 5000);
    QCOMPARE (last ().address, QByteArray {"169.254.1.2"});
    Records another;
    another.instance (two, madeUpType).server (fullTwo, host, 4532).strings (fullTwo, strings)
      .address (host, 169, 254, 9, 9);
    hand (browser, another);
    QTest::qWait (500);
    QCOMPARE (found.size (), 2);

    // it gives way to one that is not of its kind, which then stays
    Records better;
    better.instance (two, madeUpType).server (fullTwo, host, 4532).strings (fullTwo, strings)
      .address (host, 169, 254, 1, 2).address (host, 198, 51, 100, 8);
    hand (browser, better);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 3, 5000);
    QCOMPARE (last ().instance, two.toUtf8 ());
    QCOMPARE (last ().address, QByteArray {"198.51.100.8"});
    hand (browser, alone);
    hand (browser, another);
    QTest::qWait (500);
    QCOMPARE (found.size (), 3);
  }

  // A host on several networks has an address on each, and Windows hands in
  // now one of them and now another. The one that was reported stays.
  Q_SLOT void theReportedAddressStays ()
  {
    auto const name = QString::fromUtf8 (uniqueName ("addresses"));
    auto const full = Records::fullName (name, madeUpType);
    auto const host = QStringLiteral ("Other-Host.local");
    QStringList const strings {QStringLiteral ("txtvers=1")};

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    browser.start (madeUpType);

    Records both;
    both.instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
      .address (host, 192, 0, 2, 7).address (host, 198, 51, 100, 8);
    hand (browser, both);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (found.at (0).at (0).value<ServiceRecord> ().address, QByteArray {"192.0.2.7"});

    // the other one first, and the other one alone, as often as Windows likes
    Records turned;
    turned.instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
      .address (host, 198, 51, 100, 8).address (host, 192, 0, 2, 7);
    Records other;
    other.instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
      .address (host, 198, 51, 100, 8);
    Records first;
    first.instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
      .address (host, 192, 0, 2, 7);
    hand (browser, turned);
    for (int repeat = 0; repeat < 3; ++repeat)
      {
        hand (browser, other);
        hand (browser, first);
      }
    QTest::qWait (500);
    QCOMPARE (found.size (), 1);

    // another host is news, and its address with it
    auto const moved = QStringLiteral ("Another-Host.local");
    Records elsewhere;
    elsewhere.instance (name, madeUpType).server (full, moved, 4532).strings (full, strings)
      .address (moved, 203, 0, 113, 9).address (host, 192, 0, 2, 7);
    hand (browser, elsewhere);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 2, 5000);
    QCOMPARE (found.at (1).at (0).value<ServiceRecord> ().host, moved.toUtf8 ());
    QCOMPARE (found.at (1).at (0).value<ServiceRecord> ().address, QByteArray {"203.0.113.9"});

    // and an instance that went and came again is taken as it comes
    Records withdrawn;
    withdrawn.instance (name, madeUpType, 0);
    hand (browser, withdrawn);
    hand (browser, other);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 3, 5000);
    QCOMPARE (gone.size (), 1);
    QCOMPARE (found.at (2).at (0).value<ServiceRecord> ().address, QByteArray {"198.51.100.8"});
  }

  // Windows keeps memory and handles for a resolve until it is cancelled,
  // also when it was answered: 74 MB and 875 handles for 400 answered ones in
  // Windows 11. So every resolve that Windows was given is cancelled, however
  // it ends. A browser asks Windows to resolve an instance that it does not
  // know yet and of which an answer lacks something.
  Q_SLOT void resolvesAreGivenBack ()
  {
    QCOMPARE (held (), 0);
    auto const host = QStringLiteral ("Other-Host.local");
    QStringList const strings {QStringLiteral ("txtvers=1"), QStringLiteral ("eq=a=b"), QStringLiteral ("flag")};
    Txt const announced {{"txtvers", "1"}, {"eq", "a=b"}, {"flag", QByteArray {}}};
    // what Windows makes of these strings when it resolves: a value is cut
    // at its '=' and a key without a value has an empty one
    Instance const answer {host, 4532, 192, 0, 2, 7
                           , {{QStringLiteral ("txtvers"), QStringLiteral ("1")}
                              , {QStringLiteral ("eq"), QStringLiteral ("a")}, {QStringLiteral ("flag"), QString {}}}};
    Txt const resolved {{"txtvers", "1"}, {"eq", "a"}, {"flag", QByteArray {""}}};
    auto const nameOf = [] (char const * suffix) {return QString::fromUtf8 (uniqueName (suffix));};
    auto const nameAlone = [] (QString const& name) {
      auto records = std::make_unique<Records> ();
      records->instance (name, madeUpType);
      return records;
    };
    auto const everything = [&] (QString const& name) {
      auto const full = Records::fullName (name, madeUpType);
      auto records = std::make_unique<Records> ();
      records->instance (name, madeUpType).server (full, host, 4532).strings (full, strings)
        .address (host, 198, 51, 100, 8);
      return records;
    };

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (madeUpType);
    auto const last = [&found] {return found.last ().at (0).value<ServiceRecord> ();};

    // The name alone: Windows is asked, once, and what it answers is
    // reported, for want of better.
    auto const one = nameOf ("resolved.1");
    hand (browser, *nameAlone (one));
    QTRY_COMPARE_WITH_TIMEOUT (held (), 1, 5000);
    hand (browser, *nameAlone (one));
    QTest::qWait (200);
    QCOMPARE (held (), 1);
    QCOMPARE (found.size (), 0);
    handResolved (browser, inCapitals (Records::fullName (one, madeUpType)), answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (held (), 0);      // answered, and cancelled all the same
    QCOMPARE (last ().instance, one.toUtf8 ());
    QCOMPARE (last ().host, host.toUtf8 ());
    QCOMPARE (last ().port, quint16 {4532});
    QCOMPARE (last ().address, QByteArray {"192.0.2.7"});
    QVERIFY (sameTxt (last ().txt, resolved));

    // It is known now: the name alone asks Windows nothing more.
    hand (browser, *nameAlone (one));
    handResolved (browser, Records::fullName (one, madeUpType), answer);  // and there is no resolve to answer
    QTest::qWait (200);
    QCOMPARE (held (), 0);
    QCOMPARE (found.size (), 1);

    // An answer with everything has the TXT record as it was announced, which
    // is news. The address that was reported stays.
    hand (browser, *everything (one));
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 2, 5000);
    QVERIFY (sameTxt (last ().txt, announced));
    QCOMPARE (last ().address, QByteArray {"192.0.2.7"});
    QCOMPARE (held (), 0);

    // A TXT record that came with the name is kept over what the resolve says.
    auto const two = nameOf ("resolved 2");
    Records withText;
    withText.instance (two, madeUpType).strings (Records::fullName (two, madeUpType), strings);
    hand (browser, withText);
    QTRY_COMPARE_WITH_TIMEOUT (held (), 1, 5000);
    handResolved (browser, Records::fullName (two, madeUpType), answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 3, 5000);
    QCOMPARE (held (), 0);
    QCOMPARE (last ().instance, two.toUtf8 ());
    QVERIFY (sameTxt (last ().txt, announced));

    // An answer with everything ends a resolve that is under way, and what
    // Windows may still say to it is not taken.
    auto const three = nameOf ("resolved 3");
    hand (browser, *nameAlone (three));
    QTRY_COMPARE_WITH_TIMEOUT (held (), 1, 5000);
    hand (browser, *everything (three));
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 4, 5000);
    QCOMPARE (held (), 0);
    QCOMPARE (last ().address, QByteArray {"198.51.100.8"});
    handResolved (browser, Records::fullName (three, madeUpType), answer);
    QTest::qWait (200);
    QCOMPARE (found.size (), 4);

    // A resolve that fails is given back too, and reports nothing.
    auto const four = nameOf ("resolved 4");
    hand (browser, *nameAlone (four));
    QTRY_COMPARE_WITH_TIMEOUT (held (), 1, 5000);
    handResolved (browser, Records::fullName (four, madeUpType), answer, ERROR_TIMEOUT);
    QTRY_COMPARE_WITH_TIMEOUT (held (), 0, 5000);
    QTest::qWait (200);
    QCOMPARE (found.size (), 4);

    // So is the resolve of an instance that goes meanwhile.
    hand (browser, *nameAlone (four));
    QTRY_COMPARE_WITH_TIMEOUT (held (), 1, 5000);
    Records withdrawn;
    withdrawn.instance (four, madeUpType, 0);
    hand (browser, withdrawn);
    QTRY_COMPARE_WITH_TIMEOUT (held (), 0, 5000);
    QCOMPARE (gone.size (), 0);

    // Windows answers none of these. No more than 32 are kept waiting, and a
    // stop gives them all back.
    for (int index = 0; index < 40; ++index)
      {
        hand (browser, *nameAlone (nameOf ("waiting") + QString::number (index)));
      }
    QTRY_COMPARE_WITH_TIMEOUT (held (), 32, 10000);
    QTest::qWait (500);
    QCOMPARE (held (), 32);
    browser.stop ();
    QCOMPARE (held (), 0);
    QCOMPARE (found.size (), 4);
    QCOMPARE (failed.size (), 0);
  }

  // An error in an answer to the browse ends the browsing, with a word.
  Q_SLOT void anErrorFromWindowsFails ()
  {
    auto const name = QString::fromUtf8 (uniqueName ("error"));
    auto const full = Records::fullName (name, madeUpType);
    Records answer;
    answer.instance (name, madeUpType).server (full, QStringLiteral ("Other-Host.local"), 4532)
      .strings (full, {QStringLiteral ("txtvers=1")}).address (QStringLiteral ("Other-Host.local"), 192, 0, 2, 7);

    ServiceBrowserWindows browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (madeUpType);
    hand (browser, Records {}, ERROR_INVALID_PARAMETER);
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 1, 5000);
    QCOMPARE (failed.at (0).at (0).toString (), QStringLiteral ("DnsServiceBrowse error 87"));

    // it has stopped
    hand (browser, answer);
    QTest::qWait (500);
    QCOMPARE (found.size (), 0);

    // and starts again
    browser.start (madeUpType);
    hand (browser, answer);
    QTRY_COMPARE_WITH_TIMEOUT (found.size (), 1, 5000);
    QCOMPARE (failed.size (), 1);
  }

  // whatever the cases above did, no resolve is left with Windows
  Q_SLOT void cleanupTestCase ()
  {
    QCOMPARE (held (), 0);
  }
};

QTEST_GUILESS_MAIN (TestServiceBrowserWindows)

#include "test_service_browser_windows.moc"
