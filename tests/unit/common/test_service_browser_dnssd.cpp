// SPDX-License-Identifier: GPL-3.0-or-later
#include <arpa/inet.h>
#include <dlfcn.h>
#include <dns_sd.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <QCoreApplication>
#include <QPointer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QtEndian>
#include <QtTest>

#include "Network/ServiceBrowserDnsSd.hpp"

namespace
{
  using Txt = QList<QPair<QByteArray, QByteArray>>;

  char const * const serviceType {"_wsjtx-test._tcp"};
  constexpr quint16 servicePort {45321};

  void DNSSD_API recordRegistered (DNSServiceRef, DNSRecordRef, DNSServiceFlags, DNSServiceErrorType, void *)
  {
  }

  // The IPv4 addresses of a host name, which only programs on this machine can
  // see: nothing is sent to the network. They are withdrawn with the object.
  class Host final
  {
  public:
    Host (QByteArray const& name, QList<QByteArray> const& addresses)
    {
      if (addresses.isEmpty ()) return;
      error_ = DNSServiceCreateConnection (&connection_);
      for (auto const& address : addresses)
        {
          if (error_) break;
          in_addr data;
          DNSRecordRef record;
          error_ = 1 == inet_pton (AF_INET, address.constData (), &data)
            ? DNSServiceRegisterRecord (connection_, &record, kDNSServiceFlagsShared
                                        , kDNSServiceInterfaceIndexLocalOnly, name.constData ()
                                        , kDNSServiceType_A, kDNSServiceClass_IN, sizeof data, &data
                                        , 0, recordRegistered, nullptr)
            : kDNSServiceErr_BadParam;
        }
    }
    ~Host () {if (connection_) DNSServiceRefDeallocate (connection_);}
    Host (Host const&) = delete;
    Host& operator = (Host const&) = delete;

    bool ok () const {return !error_;}

  private:
    DNSServiceRef connection_ {nullptr};
    DNSServiceErrorType error_ {kDNSServiceErr_NoError};
  };

  // A service that only programs on this machine can see: nothing is sent to
  // the network. It is withdrawn with the object. Its host is a name of its
  // own with the given addresses, which are registered in the same way: so the
  // system has an address to give for the host, and the test knows which.
  class Registration final
  {
  public:
    explicit Registration (QByteArray const& name, QList<QByteArray> const& addresses = {"192.0.2.7"})
      : host_ {"wsjtx-test-" + QByteArray::number (QCoreApplication::applicationPid ()) + '-'
               + QByteArray::number (++hosts_) + ".local."}
      , addresses_ {host_, addresses}
    {
      TXTRecordRef txt;
      TXTRecordCreate (&txt, 0, nullptr);
      error_ = TXTRecordSetValue (&txt, "k", 1, "v");
      if (!error_) error_ = TXTRecordSetValue (&txt, "flag", 0, nullptr);
      if (!error_)
        {
          error_ = DNSServiceRegister (&service_, 0, kDNSServiceInterfaceIndexLocalOnly
                                       , name.constData (), serviceType, nullptr, host_.constData ()
                                       , qToBigEndian (servicePort)
                                       , TXTRecordGetLength (&txt), TXTRecordGetBytesPtr (&txt)
                                       , nullptr, nullptr);
        }
      TXTRecordDeallocate (&txt);
    }
    ~Registration () {withdraw ();}
    Registration (Registration const&) = delete;
    Registration& operator = (Registration const&) = delete;

    bool ok () const {return !error_ && addresses_.ok ();}
    QByteArray const& host () const {return host_;}
    void withdraw ()
    {
      if (service_) DNSServiceRefDeallocate (service_);
      service_ = nullptr;
    }

  private:
    static inline int hosts_ {0};

    QByteArray const host_;
    Host const addresses_;
    DNSServiceRef service_ {nullptr};
    DNSServiceErrorType error_ {kDNSServiceErr_NoError};
  };

  // Other runs of this test may be announcing at the same time, so every name
  // has the process id and only reports of that name count. The number keeps
  // the rows of one case apart.
  QByteArray uniqueName (char const * suffix = "")
  {
    static int names {0};
    return "wsjtx test " + QByteArray::number (QCoreApplication::applicationPid ()) + ' '
      + QByteArray::number (++names) + suffix;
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

  // What DNSServiceResolve below does to the requests for one instance.
  enum class ResolveFault {none, call, answer, silence};
  struct
  {
    ResolveFault fault {ResolveFault::none};
    QByteArray instance;
    int failures {0};
    DNSServiceResolveReply callback {nullptr};
  } resolveFaults;

  // What DNSServiceGetAddrInfo below does to the requests for one host, and
  // what the last request asked for.
  enum class AddressFault {none, call, answer, silence, otherFamily, moreComing};
  struct
  {
    AddressFault fault {AddressFault::none};
    QByteArray host;
    int failures {0};
    DNSServiceGetAddrInfoReply callback {nullptr};
    DNSServiceFlags flags {0};
    DNSServiceProtocol protocol {0};
    uint32_t interfaceIndex {0};
  } addressFaults;

  // the host whose address a silenced request asks for instead
  QByteArray hostOfNobody (QByteArray const& host)
  {
    return "nobody-" + host;
  }

  // What the two calls that open a connection do, further below.
  struct
  {
    DNSServiceErrorType error {kDNSServiceErr_NoError};
    bool noSocket {false};
  } connectionFaults;

  // Hands an answer on as an error.
  void DNSSD_API failedAnswer (DNSServiceRef service, DNSServiceFlags flags, uint32_t interfaceIndex
                               , DNSServiceErrorType, char const * fullName, char const * host
                               , uint16_t port, uint16_t txtSize, unsigned char const * txt
                               , void * context)
  {
    ++resolveFaults.failures;
    resolveFaults.callback (service, flags, interfaceIndex, kDNSServiceErr_Unknown, fullName, host
                            , port, txtSize, txt, context);
  }

  // Hands the answer with an address on as an error, as an address of another
  // family, or as a link-local address with more answers said to be queued.
  void DNSSD_API changedAddress (DNSServiceRef service, DNSServiceFlags flags, uint32_t interfaceIndex
                                 , DNSServiceErrorType error, char const * host, sockaddr const * address
                                 , uint32_t ttl, void * context)
  {
    ++addressFaults.failures;
    switch (addressFaults.fault)
      {
      case AddressFault::answer:
        addressFaults.callback (service, flags, interfaceIndex, kDNSServiceErr_Unknown, host, address
                                , ttl, context);
        break;

      case AddressFault::otherFamily:
        {
          sockaddr_in6 other {};
          other.sin6_len = sizeof other;
          other.sin6_family = AF_INET6;
          inet_pton (AF_INET6, "2001:db8::1", &other.sin6_addr);
          addressFaults.callback (service, flags, interfaceIndex, error, host
                                  , reinterpret_cast<sockaddr const *> (&other), ttl, context);
        }
        break;

      case AddressFault::moreComing:
        {
          sockaddr_in linkLocal {};
          linkLocal.sin_len = sizeof linkLocal;
          linkLocal.sin_family = AF_INET;
          inet_pton (AF_INET, "169.254.10.1", &linkLocal.sin_addr);
          addressFaults.callback (service, flags | kDNSServiceFlagsMoreComing, interfaceIndex, error, host
                                  , reinterpret_cast<sockaddr const *> (&linkLocal), ttl, context);
        }
        break;

      default:
        addressFaults.callback (service, flags, interfaceIndex, error, host, address, ttl, context);
        break;
      }
  }
}

// The linker prefers this definition and the three after it to the system's, for
// the browser too. That works because wsjt_qt is a static library, so that the
// browser is linked into this program; in a shared one it would go on calling
// the system's. They pass every request on, except for the faults asked for.
DNSServiceErrorType DNSSD_API DNSServiceResolve (DNSServiceRef * service, DNSServiceFlags flags
                                                 , uint32_t interfaceIndex, char const * name
                                                 , char const * type, char const * domain
                                                 , DNSServiceResolveReply callback, void * context)
{
  static auto const systemResolve = reinterpret_cast<decltype (&DNSServiceResolve)> (
    dlsym (RTLD_NEXT, "DNSServiceResolve"));
  if (!systemResolve) return kDNSServiceErr_Unsupported;
  if (resolveFaults.fault != ResolveFault::none && resolveFaults.instance == name)
    {
      if (ResolveFault::call == resolveFaults.fault)
        {
          ++resolveFaults.failures;
          *service = nullptr;
          return kDNSServiceErr_Unknown;
        }
      if (ResolveFault::silence == resolveFaults.fault)
        {
          // a name that nobody announces: the request stays open, unanswered
          ++resolveFaults.failures;
          auto const nobody = resolveFaults.instance + " nobody";
          return systemResolve (service, flags, interfaceIndex, nobody.constData (), type, domain
                                , callback, context);
        }
      resolveFaults.callback = callback;
      callback = failedAnswer;
    }
  return systemResolve (service, flags, interfaceIndex, name, type, domain, callback, context);
}

DNSServiceErrorType DNSSD_API DNSServiceGetAddrInfo (DNSServiceRef * service, DNSServiceFlags flags
                                                     , uint32_t interfaceIndex, DNSServiceProtocol protocol
                                                     , char const * host
                                                     , DNSServiceGetAddrInfoReply callback, void * context)
{
  static auto const systemGetAddrInfo = reinterpret_cast<decltype (&DNSServiceGetAddrInfo)> (
    dlsym (RTLD_NEXT, "DNSServiceGetAddrInfo"));
  if (!systemGetAddrInfo) return kDNSServiceErr_Unsupported;
  addressFaults.flags = flags;
  addressFaults.protocol = protocol;
  addressFaults.interfaceIndex = interfaceIndex;
  if (addressFaults.fault != AddressFault::none && addressFaults.host == host)
    {
      if (AddressFault::call == addressFaults.fault)
        {
          ++addressFaults.failures;
          *service = nullptr;
          return kDNSServiceErr_Unknown;
        }
      if (AddressFault::silence == addressFaults.fault)
        {
          // a host that has no address: the request stays open, unanswered
          ++addressFaults.failures;
          return systemGetAddrInfo (service, flags, interfaceIndex, protocol
                                    , hostOfNobody (addressFaults.host).constData (), callback, context);
        }
      addressFaults.callback = callback;
      callback = changedAddress;
    }
  return systemGetAddrInfo (service, flags, interfaceIndex, protocol, host, callback, context);
}

DNSServiceErrorType DNSSD_API DNSServiceCreateConnection (DNSServiceRef * service)
{
  static auto const systemCreate = reinterpret_cast<decltype (&DNSServiceCreateConnection)> (
    dlsym (RTLD_NEXT, "DNSServiceCreateConnection"));
  if (!systemCreate) return kDNSServiceErr_Unsupported;
  return connectionFaults.error ? connectionFaults.error : systemCreate (service);
}

dnssd_sock_t DNSSD_API DNSServiceRefSockFD (DNSServiceRef service)
{
  static auto const systemSocket = reinterpret_cast<decltype (&DNSServiceRefSockFD)> (
    dlsym (RTLD_NEXT, "DNSServiceRefSockFD"));
  return !systemSocket || connectionFaults.noSocket ? -1 : systemSocket (service);
}

class TestServiceBrowserDnsSd final
  : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void initTestCase ()
  {
    qRegisterMetaType<ServiceRecord> ();
  }

  Q_SLOT void findsAndLosesALocalOnlyService ()
  {
    auto const name = uniqueName ();
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);

    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 5000);
    auto const record = foundRecords (found, name).first ();
    QCOMPARE (record.type, QByteArray {serviceType});
    QCOMPARE (record.port, servicePort);
    QCOMPARE (record.txt, (Txt {{"k", "v"}, {"flag", QByteArray {}}}));
    QVERIFY (record.txt.at (1).second.isNull ());
    QCOMPARE (record.host, service.host ());
    QVERIFY (record.address.isEmpty ());
    QVERIFY (!lost (gone, record));

    // the same once more, with the address of the host on that interface
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    auto const again = foundRecords (found, name).at (1);
    QCOMPARE (again.address, QByteArray {"192.0.2.7"});
    QCOMPARE (again.id (), record.id ());
    QCOMPARE (again.interfaceIndex, record.interfaceIndex);
    QCOMPARE (again.host, record.host);
    QCOMPARE (again.port, record.port);
    QCOMPARE (again.txt, record.txt);
    QVERIFY (again.txt.at (1).second.isNull ());
    QVERIFY (addressFaults.flags & kDNSServiceFlagsShareConnection);
    QCOMPARE (addressFaults.protocol, static_cast<DNSServiceProtocol> (kDNSServiceProtocol_IPv4));
    QCOMPARE (addressFaults.interfaceIndex, record.interfaceIndex);
    QVERIFY (!lost (gone, record));

    service.withdraw ();
    QTRY_VERIFY_WITH_TIMEOUT (lost (gone, record), 5000);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void stopSilences ()
  {
    auto const name = uniqueName (" stop");
    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (serviceType);
    browser.stop ();

    Registration service {name};
    QVERIFY (service.ok ());
    QTest::qWait (1000);
    QCOMPARE (found.size (), 0);

    // the service was there to be found, and a stopped browser starts again
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 5000);
  }

  // Closing the connection releases the open requests with it; releasing one of
  // them again afterwards would be an error.
  Q_SLOT void stopWithAnOpenResolve ()
  {
    auto const name = uniqueName (" open");
    Registration service {name};
    QVERIFY (service.ok ());
    resolveFaults = {ResolveFault::silence, name, 0, nullptr};

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (resolveFaults.failures >= 1, 5000);
    QCOMPARE (foundRecords (found, name).size (), 0);

    browser.stop ();
    found.clear ();
    gone.clear ();
    Registration late {name + " nobody"};  // would answer the request
    QVERIFY (late.ok ());
    QTest::qWait (1000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);

    resolveFaults = {};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 5000);
    QCOMPARE (failed.size (), 0);
  }

  // The same between the two reports of a service, when the request for the
  // address of its host is open.
  Q_SLOT void stopWithAnOpenAddressRequest ()
  {
    auto const name = uniqueName (" address");
    Registration service {name};
    QVERIFY (service.ok ());
    addressFaults.fault = AddressFault::silence;
    addressFaults.host = service.host ();

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (addressFaults.failures >= 1, 5000);
    QCOMPARE (foundRecords (found, name).size (), 1);
    QVERIFY (foundRecords (found, name).first ().address.isEmpty ());

    browser.stop ();
    found.clear ();
    gone.clear ();
    Host late {hostOfNobody (service.host ()), {"192.0.2.9"}};  // would answer the request
    QVERIFY (late.ok ());
    QTest::qWait (2000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);

    addressFaults = {};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    QCOMPARE (foundRecords (found, name).at (1).address, QByteArray {"192.0.2.7"});
    QCOMPARE (failed.size (), 0);
  }

  // The request waits for as long as the service is there.
  Q_SLOT void addressThatComesLaterIsReported ()
  {
    auto const name = uniqueName (" later");
    Registration service {name};
    QVERIFY (service.ok ());
    addressFaults.fault = AddressFault::silence;
    addressFaults.host = service.host ();

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (addressFaults.failures >= 1, 5000);
    QTest::qWait (1000);
    QCOMPARE (foundRecords (found, name).size (), 1);

    Host late {hostOfNobody (service.host ()), {"192.0.2.9"}};
    QVERIFY (late.ok ());
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    QCOMPARE (foundRecords (found, name).at (1).address, QByteArray {"192.0.2.9"});
    QTest::qWait (1000);        // one answer is enough
    QCOMPARE (foundRecords (found, name).size (), 2);
  }

  // An address that comes for a service that is gone must not bring it back.
  Q_SLOT void lostWithAnOpenAddressRequest ()
  {
    auto const name = uniqueName (" gone");
    Registration service {name};
    QVERIFY (service.ok ());
    addressFaults.fault = AddressFault::silence;
    addressFaults.host = service.host ();

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (addressFaults.failures >= 1, 5000);
    QCOMPARE (foundRecords (found, name).size (), 1);
    auto const record = foundRecords (found, name).first ();

    service.withdraw ();
    QTRY_VERIFY_WITH_TIMEOUT (lost (gone, record), 5000);
    Host late {hostOfNobody (service.host ()), {"192.0.2.9"}};  // would answer the request
    QVERIFY (late.ok ());
    QTest::qWait (2000);
    QCOMPARE (foundRecords (found, name).size (), 1);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void oneAddressOfAHostWithSeveral_data ()
  {
    QTest::addColumn<QList<QByteArray>> ("addresses");
    QTest::addColumn<QList<QByteArray>> ("expected");  // any of these: the system chooses the order

    using Addresses = QList<QByteArray>;
    QTest::newRow ("link-local, then another") << Addresses {"169.254.10.1", "192.0.2.7"}
                                               << Addresses {"192.0.2.7"};
    QTest::newRow ("another, then link-local") << Addresses {"192.0.2.7", "169.254.10.1"}
                                               << Addresses {"192.0.2.7"};
    QTest::newRow ("link-local between others") << Addresses {"169.254.10.1", "192.0.2.7", "169.254.10.2"}
                                                << Addresses {"192.0.2.7"};
    QTest::newRow ("only link-local") << Addresses {"169.254.10.1", "169.254.10.2"}
                                      << Addresses {"169.254.10.1", "169.254.10.2"};
    QTest::newRow ("no link-local") << Addresses {"192.0.2.9", "192.0.2.7"}
                                    << Addresses {"192.0.2.9", "192.0.2.7"};
  }

  Q_SLOT void oneAddressOfAHostWithSeveral ()
  {
    QFETCH (QList<QByteArray>, addresses);
    QFETCH (QList<QByteArray>, expected);
    auto const name = uniqueName (" several");
    Registration service {name, addresses};
    QVERIFY (service.ok ());

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    QTest::qWait (1000);        // time for a third report
    QCOMPARE (foundRecords (found, name).size (), 2);
    QVERIFY (foundRecords (found, name).at (0).address.isEmpty ());
    QVERIFY2 (expected.contains (foundRecords (found, name).at (1).address)
              , foundRecords (found, name).at (1).address.constData ());
    QCOMPARE (failed.size (), 0);
  }

  // More answers said to be queued may be those of other requests. A
  // link-local address that waited for a better one is then reported when
  // they have been handled.
  Q_SLOT void linkLocalAddressDoesNotWaitForEver ()
  {
    auto const name = uniqueName (" waiting");
    Registration service {name};
    QVERIFY (service.ok ());
    addressFaults.fault = AddressFault::moreComing;
    addressFaults.host = service.host ();

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    QCOMPARE (foundRecords (found, name).at (1).address, QByteArray {"169.254.10.1"});
    QTest::qWait (1000);        // time for a third report
    QCOMPARE (foundRecords (found, name).size (), 2);
    QCOMPARE (addressFaults.failures, 1);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void oneReportWithoutAnAddress_data ()
  {
    QTest::addColumn<int> ("fault");
    QTest::newRow ("the host has none") << static_cast<int> (AddressFault::none);
    QTest::newRow ("the call fails") << static_cast<int> (AddressFault::call);
    QTest::newRow ("the answer is an error") << static_cast<int> (AddressFault::answer);
    QTest::newRow ("the answer is not IPv4") << static_cast<int> (AddressFault::otherFamily);
  }

  // Such a service is reported once, and browsing goes on.
  Q_SLOT void oneReportWithoutAnAddress ()
  {
    QFETCH (int, fault);
    auto const bare = uniqueName (" bare");
    auto const sound = uniqueName (" sound");
    auto const hasFault = static_cast<AddressFault> (fault) != AddressFault::none;
    Registration bareService {bare, hasFault ? QList<QByteArray> {"192.0.2.9"} : QList<QByteArray> {}};
    QVERIFY (bareService.ok ());
    addressFaults.fault = static_cast<AddressFault> (fault);
    addressFaults.host = bareService.host ();

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, bare).isEmpty (), 5000);
    if (hasFault) QTRY_VERIFY_WITH_TIMEOUT (addressFaults.failures >= 1, 5000);

    Registration soundService {sound};
    QVERIFY (soundService.ok ());
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, sound).size () >= 2, 10000);
    QCOMPARE (foundRecords (found, sound).at (1).address, QByteArray {"192.0.2.7"});
    QTest::qWait (1000);        // time for a second report
    QCOMPARE (foundRecords (found, bare).size (), 1);
    auto const record = foundRecords (found, bare).first ();
    QVERIFY (record.address.isEmpty ());
    QCOMPARE (record.host, bareService.host ());
    QCOMPARE (failed.size (), 0);
    QVERIFY (!lost (gone, record));

    bareService.withdraw ();
    QTRY_VERIFY_WITH_TIMEOUT (lost (gone, record), 5000);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void startTwiceIsOneBrowse ()
  {
    auto const name = uniqueName (" twice");
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    browser.start (serviceType);
    // one browse reports a service twice: as it is found, and with its address
    QTRY_VERIFY_WITH_TIMEOUT (foundRecords (found, name).size () >= 2, 10000);
    QCOMPARE (foundRecords (found, name).size (), 2);
    QVERIFY (foundRecords (found, name).at (0).address.isEmpty ());
    QCOMPARE (foundRecords (found, name).at (1).address, QByteArray {"192.0.2.7"});

    // a browse that began anew would report the service again
    browser.start (serviceType);
    QTest::qWait (1000);
    QCOMPARE (foundRecords (found, name).size (), 2);
    QCOMPARE (gone.size (), 0);
  }

  Q_SLOT void receiverMayStopRestartAndDelete_data ()
  {
    QTest::addColumn<bool> ("withAddress");
    QTest::addColumn<bool> ("waiting");
    QTest::newRow ("at the first report") << false << false;
    QTest::newRow ("at the report with the address") << true << false;
    QTest::newRow ("at the report with an address that waited") << true << true;
  }

  // A receiver may stop, restart or delete the browser while it is being told
  // about a service.
  Q_SLOT void receiverMayStopRestartAndDelete ()
  {
    QFETCH (bool, withAddress);
    QFETCH (bool, waiting);
    auto const name = uniqueName (" receiver");
    Registration service {name};
    QVERIFY (service.ok ());
    if (waiting)
      {
        addressFaults.fault = AddressFault::moreComing;
        addressFaults.host = service.host ();
      }

    QPointer<ServiceBrowserDnsSd> browser {
      new ServiceBrowserDnsSd {nullptr, kDNSServiceInterfaceIndexLocalOnly}};
    // when this case fails: the receiver below must not outlive what it refers to
    auto const cleanup = qScopeGuard ([&browser] {delete browser;});
    int reports {0};
    connect (browser, &ServiceBrowser::serviceFound, this, [&] (ServiceRecord const& record) {
        if (record.instance != name || record.address.isEmpty () == withAddress) return;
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
    QTRY_VERIFY_WITH_TIMEOUT (!browser, 10000);
    QTest::qWait (100);         // nothing may arrive for the deleted browser
    QCOMPARE (reports, 2);
  }

  Q_SLOT void failedOnceThenStartWorksAgain ()
  {
    auto const name = uniqueName (" failed");
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start ("not a service type");
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 1, 5000);
    QTest::qWait (100);         // time for a second report
    QCOMPARE (failed.size (), 1);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);

    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 5000);
    QCOMPARE (failed.size (), 1);
  }

  Q_SLOT void connectionWithoutASocketIsAFailure ()
  {
    auto const name = uniqueName (" socket");
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    connectionFaults.noSocket = true;
    browser.start (serviceType);
    QCOMPARE (failed.size (), 1);

    connectionFaults.noSocket = false;
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 5000);
    QCOMPARE (failed.size (), 1);
  }

  Q_SLOT void failureSaysWhy_data ()
  {
    QTest::addColumn<int> ("error");
    QTest::addColumn<QString> ("reason");
    QTest::newRow ("refused") << static_cast<int> (kDNSServiceErr_PolicyDenied)
                              << QString {"DNS-SD error -65570 (local network access was refused)"};
    QTest::newRow ("no service") << static_cast<int> (kDNSServiceErr_ServiceNotRunning)
                                 << QString {"DNS-SD error -65563 (the DNS-SD service is not running)"};
    QTest::newRow ("other") << static_cast<int> (kDNSServiceErr_NoMemory)
                            << QString {"DNS-SD error -65539"};
  }

  Q_SLOT void failureSaysWhy ()
  {
    QFETCH (int, error);
    QFETCH (QString, reason);
    connectionFaults.error = error;

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QCOMPARE (failed.size (), 1);
    QCOMPARE (failed.first ().first ().toString (), reason);
  }

  Q_SLOT void browsingGoesOnAfterAFailedResolve_data ()
  {
    QTest::addColumn<int> ("fault");
    QTest::newRow ("the call fails") << static_cast<int> (ResolveFault::call);
    QTest::newRow ("the answer is an error") << static_cast<int> (ResolveFault::answer);
  }

  Q_SLOT void browsingGoesOnAfterAFailedResolve ()
  {
    QFETCH (int, fault);
    auto const broken = uniqueName (" broken");
    auto const sound = uniqueName (" sound");
    resolveFaults = {static_cast<ResolveFault> (fault), broken, 0, nullptr};

    ServiceBrowserDnsSd browser {nullptr, kDNSServiceInterfaceIndexLocalOnly};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);

    Registration brokenService {broken};
    QVERIFY (brokenService.ok ());
    QTRY_VERIFY_WITH_TIMEOUT (resolveFaults.failures >= 1, 5000);

    Registration soundService {sound};
    QVERIFY (soundService.ok ());
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, sound).isEmpty (), 5000);
    QCOMPARE (foundRecords (found, broken).size (), 0);
    QCOMPARE (failed.size (), 0);
    for (auto const& arguments : gone)
      {
        QVERIFY (!arguments.at (0).toByteArray ().startsWith (broken + '\n'));
      }
  }

  Q_SLOT void cleanup ()
  {
    resolveFaults = {};
    addressFaults = {};
    connectionFaults = {};
  }
};

QTEST_GUILESS_MAIN (TestServiceBrowserDnsSd)

#include "test_service_browser_dnssd.moc"
