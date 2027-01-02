// SPDX-License-Identifier: GPL-3.0-or-later
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

#include "Network/ServiceBrowserAvahi.hpp"

namespace
{
  using Txt = QList<QPair<QByteArray, QByteArray>>;

  char const * const serviceType {"_wsjtx-test._tcp"};
  constexpr quint16 servicePort {46830};

  QString avahiName () {return QStringLiteral ("org.freedesktop.Avahi");}
  QString serverInterface () {return QStringLiteral ("org.freedesktop.Avahi.Server");}
  QString groupInterface () {return QStringLiteral ("org.freedesktop.Avahi.EntryGroup");}
  QString browserInterface () {return QStringLiteral ("org.freedesktop.Avahi.ServiceBrowser");}
  QString resolverInterface () {return QStringLiteral ("org.freedesktop.Avahi.ServiceResolver");}

  // An array of byte arrays as D-Bus sends it, without telling Qt anything
  // about the type that the program itself does not tell it.
  QVariant byteArrays (QList<QByteArray> const& list)
  {
    QDBusArgument argument;
    argument << list;
    return QVariant::fromValue (argument);
  }

  // A service announced through the daemon. It is withdrawn with the object.
  class Registration final
  {
  public:
    explicit Registration (QByteArray const& name)
    {
      auto const made = bus_.call (QDBusMessage::createMethodCall (
                                     avahiName (), QStringLiteral ("/"), serverInterface ()
                                     , QStringLiteral ("EntryGroupNew")));
      if (made.type () != QDBusMessage::ReplyMessage || made.arguments ().isEmpty ()) return;
      group_ = made.arguments ().first ().value<QDBusObjectPath> ().path ();

      auto add = QDBusMessage::createMethodCall (avahiName (), group_, groupInterface ()
                                                 , QStringLiteral ("AddService"));
      add << -1 << -1 << quint32 {0} << QString::fromUtf8 (name) << QString {serviceType}
          << QString {} << QString {} << QVariant::fromValue (servicePort)
          << byteArrays ({"txtvers=1", "empty=", "flag", "eq=a=b"});
      ok_ = bus_.call (add).type () == QDBusMessage::ReplyMessage
        && bus_.call (QDBusMessage::createMethodCall (avahiName (), group_, groupInterface ()
                                                      , QStringLiteral ("Commit"))).type ()
           == QDBusMessage::ReplyMessage;
    }
    ~Registration () {withdraw ();}
    Registration (Registration const&) = delete;
    Registration& operator = (Registration const&) = delete;

    bool ok () const {return ok_;}
    void withdraw ()
    {
      if (!group_.isEmpty ())
        {
          bus_.call (QDBusMessage::createMethodCall (avahiName (), group_, groupInterface ()
                                                     , QStringLiteral ("Free")));
        }
      group_.clear ();
    }

  private:
    QDBusConnection bus_ {QDBusConnection::systemBus ()};
    QString group_;
    bool ok_ {false};
  };

  // Other runs of this test may be announcing at the same time, so every name
  // has the process id and only reports of that name count. A space, a dot
  // and a letter outside ASCII have to arrive as they were sent.
  QByteArray uniqueName (char const * suffix = "")
  {
    return "wsjtx t\xc3\xa9st 1.0 " + QByteArray::number (QCoreApplication::applicationPid ()) + suffix;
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

  QSet<quint32> interfaces (QList<ServiceRecord> const& records)
  {
    QSet<quint32> indexes;
    for (auto const& record : records) indexes << record.interfaceIndex;
    return indexes;
  }

  int lostCount (QSignalSpy const& spy, QByteArray const& id, quint32 interfaceIndex)
  {
    int count {0};
    for (auto const& arguments : spy)
      {
        if (arguments.at (0).toByteArray () == id && arguments.at (1).toUInt () == interfaceIndex) ++count;
      }
    return count;
  }

  // The IPv4 addresses of this machine's interfaces, in dotted decimal.
  QSet<QByteArray> ownAddresses ()
  {
    QSet<QByteArray> addresses;
    ifaddrs * list {nullptr};
    if (getifaddrs (&list)) return addresses;
    for (auto const * entry = list; entry; entry = entry->ifa_next)
      {
        if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET) continue;
        char text[INET_ADDRSTRLEN];
        auto const * const address = reinterpret_cast<sockaddr_in const *> (entry->ifa_addr);
        if (inet_ntop (AF_INET, &address->sin_addr, text, sizeof text)) addresses << QByteArray {text};
      }
    freeifaddrs (list);
    return addresses;
  }

  // Stands in for the daemon on a bus of this test's own. It answers what the
  // browser asks and tells it only what the test says.
  class StandIn final
    : public QDBusVirtualObject
  {
  public:
    struct Resolver
    {
      QString path;
      int interface;
      int protocol;
      QString name;
      int addressProtocol;      // -1 any, 0 IPv4
      quint32 flags;            // 8 asks for no address
    };

    explicit StandIn (QDBusConnection const& bus)
      : bus_ {bus}
    {
      bus_.registerVirtualObject (QStringLiteral ("/"), this, QDBusConnection::SubPath);
    }

    QString introspect (QString const&) const override {return QString {};}

    bool handleMessage (QDBusMessage const& call, QDBusConnection const&) override
    {
      auto const member = call.member ();
      if (member == QLatin1String {"ServiceBrowserNew"})
        {
          client_ = call.service ();
          browsers << QStringLiteral ("/standin/browser%1").arg (++serial_);
          for (auto const& name : itemsBeforeTheAnswer) item ("ItemNew", 2, 0, name);
          answer (call, browsers.last ());
        }
      else if (member == QLatin1String {"ServiceResolverNew"})
        {
          auto const arguments = call.arguments ();
          resolvers << Resolver {QStringLiteral ("/standin/resolver%1").arg (++serial_)
                                 , arguments.at (0).toInt (), arguments.at (1).toInt ()
                                 , arguments.at (2).toString (), arguments.at (5).toInt ()
                                 , arguments.at (6).toUInt ()};
          if (foundBeforeTheAnswer) found (resolvers.last ());
          answer (call, resolvers.last ().path);
        }
      else if (member == QLatin1String {"Free"})
        {
          freed << call.path ();
          if (call.isReplyRequired ()) bus_.send (call.createReply ());
        }
      else
        {
          return false;
        }
      return true;
    }

    void item (char const * signal, int interface, int protocol, QString const& name)
    {
      auto message = QDBusMessage::createTargetedSignal (client_, browsers.last (), browserInterface ()
                                                         , QLatin1String {signal});
      message << interface << protocol << name << QString {serviceType} << QStringLiteral ("local")
              << quint32 {0};
      bus_.send (message);
    }

    // txt in the announced order; the daemon tells the strings last first
    void found (Resolver const& resolver, QList<QByteArray> const& txt = {"k=v"}
                , QString const& address = QStringLiteral ("192.0.2.7"))
    {
      QList<QByteArray> lastFirst;
      for (auto const& string : txt) lastFirst.prepend (string);
      auto message = QDBusMessage::createTargetedSignal (client_, resolver.path, resolverInterface ()
                                                         , QStringLiteral ("Found"));
      message << resolver.interface << resolver.protocol << resolver.name << QString {serviceType}
              << QStringLiteral ("local") << QStringLiteral ("stand-in.local") << resolver.protocol
              << address << QVariant::fromValue (servicePort) << byteArrays (lastFirst) << quint32 {0};
      bus_.send (message);
    }

    void failure (QString const& path, QString const& interface)
    {
      auto message = QDBusMessage::createTargetedSignal (client_, path, interface
                                                         , QStringLiteral ("Failure"));
      message << QStringLiteral ("made up");
      bus_.send (message);
    }

    // give the answers that were kept back while answers was false
    void answerNow ()
    {
      answers = true;
      auto const kept = unanswered_;
      unanswered_.clear ();
      for (auto const& call : kept) answer (call.first, call.second);
    }

    // let go of the connection, so that it can be closed
    void forgetTheBus ()
    {
      bus_ = QDBusConnection {QStringLiteral ("no connection")};
    }

    bool answers {true};
    bool foundBeforeTheAnswer {false};
    QStringList itemsBeforeTheAnswer;
    QStringList browsers;       // the paths handed out, in order
    QList<Resolver> resolvers;  // in the order they were asked for
    QStringList freed;          // the paths of the objects the browser gave back

  private:
    void answer (QDBusMessage const& call, QString const& path)
    {
      if (answers) bus_.send (call.createReply (QVariant::fromValue (QDBusObjectPath {path})));
      else unanswered_ << qMakePair (call, path);
    }

    QDBusConnection bus_;
    QString client_;
    int serial_ {0};
    QList<QPair<QDBusMessage, QString>> unanswered_;
  };

  // A connection for the browser and one for the stand-in, on the test's bus.
  class Bench final
  {
  public:
    explicit Bench (QString const& address)
      : clientName_ {QStringLiteral ("client %1").arg (++count_)}
      , daemonName_ {QStringLiteral ("daemon %1").arg (count_)}
      , client {QDBusConnection::connectToBus (address, clientName_)}
      , daemon {QDBusConnection::connectToBus (address, daemonName_)}
      , standIn {daemon}
    {
    }
    ~Bench ()
    {
      QDBusConnection::disconnectFromBus (clientName_);
      leave ();
    }
    Bench (Bench const&) = delete;
    Bench& operator = (Bench const&) = delete;

    bool ok () const {return client.isConnected () && daemon.isConnected ();}
    QString daemonService () const {return daemon.baseService ();}
    // As when the daemon ends. A connection is closed when nothing holds it.
    void leave ()
    {
      standIn.forgetTheBus ();
      daemon = QDBusConnection {QStringLiteral ("no connection")};
      QDBusConnection::disconnectFromBus (daemonName_);
    }

  private:
    static int count_;
    QString const clientName_;
    QString const daemonName_;

  public:
    QDBusConnection client;
    QDBusConnection daemon;
    StandIn standIn;
  };
  int Bench::count_ {0};
}

class TestServiceBrowserAvahi final
  : public QObject
{
  Q_OBJECT

private:
  // empty when the Avahi daemon can be asked
  QString noAvahi () const
  {
    auto const bus = QDBusConnection::systemBus ();
    if (!bus.isConnected ()) return QStringLiteral ("there is no D-Bus system bus");
    if (!bus.interface ()->isServiceRegistered (avahiName ()).value ())
      {
        return QStringLiteral ("there is no Avahi daemon on the D-Bus system bus");
      }
    return QString {};
  }

  Q_SLOT void initTestCase ()
  {
    qRegisterMetaType<ServiceRecord> ();

    // A bus of this test's own, for the stand-in: only the daemon itself may
    // answer calls on the system bus.
    auto const program = QStandardPaths::findExecutable (QStringLiteral ("dbus-daemon"));
    if (program.isEmpty ()) return;
    ownBus_.setProcessChannelMode (QProcess::ForwardedErrorChannel);
    ownBus_.start (program, {QStringLiteral ("--session"), QStringLiteral ("--nofork")
                             , QStringLiteral ("--nosyslog"), QStringLiteral ("--print-address")});
    if (ownBus_.waitForStarted (5000) && ownBus_.waitForReadyRead (5000))
      {
        ownBusAddress_ = QString::fromLocal8Bit (ownBus_.readLine ()).trimmed ();
      }
  }

  Q_SLOT void cleanupTestCase ()
  {
    if (ownBus_.state () != QProcess::NotRunning)
      {
        ownBus_.terminate ();
        if (!ownBus_.waitForFinished (5000)) ownBus_.kill ();
        ownBus_.waitForFinished (5000);
      }
  }

  Q_SLOT void findsAndLosesAService ()
  {
    if (!noAvahi ().isEmpty ()) QSKIP (qPrintable (noAvahi ()));
    auto const name = uniqueName ();
    Registration service {name};
    QVERIFY (service.ok ());

    ServiceBrowserAvahi browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);

    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 10000);
    QTest::qWait (1000);        // time for the other interfaces and protocols
    auto const records = foundRecords (found, name);
    auto const own = ownAddresses ();
    bool withOwnAddress {false};
    for (auto const& record : records)
      {
        QCOMPARE (record.instance, name);
        QCOMPARE (record.type, QByteArray {serviceType});
        QCOMPARE (record.domain, QByteArray {"local."});
        QCOMPARE (record.port, servicePort);
        QCOMPARE (record.txt, (Txt {{"txtvers", "1"}, {"empty", ""}, {"flag", QByteArray {}}
                                    , {"eq", "a=b"}}));
        QVERIFY (!record.txt.at (1).second.isNull ());
        QVERIFY (record.txt.at (2).second.isNull ());
        QVERIFY (!record.host.isEmpty ());
        QVERIFY (record.interfaceIndex > 0);
        // The announcing machine is this one. An interface that has no IPv4
        // address reports the service without an address.
        if (!record.address.isEmpty ())
          {
            QVERIFY2 (own.contains (record.address), record.address.constData ());
            withOwnAddress = true;
          }
        QCOMPARE (lostCount (gone, record.id (), record.interfaceIndex), 0);
      }
    QVERIFY (withOwnAddress);

    service.withdraw ();
    auto const id = records.first ().id ();
    for (auto const index : interfaces (records))
      {
        QTRY_COMPARE_WITH_TIMEOUT (lostCount (gone, id, index), 1, 10000);
      }
    QTest::qWait (500);         // time for a second report
    for (auto const index : interfaces (records)) QCOMPARE (lostCount (gone, id, index), 1);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void stopSilences ()
  {
    if (!noAvahi ().isEmpty ()) QSKIP (qPrintable (noAvahi ()));
    auto const name = uniqueName (" stop");
    ServiceBrowserAvahi browser;
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    browser.stop ();

    // a second browser tells when there is something to hear
    ServiceBrowserAvahi witness;
    QSignalSpy witnessFound {&witness, &ServiceBrowser::serviceFound};
    QSignalSpy witnessGone {&witness, &ServiceBrowser::serviceLost};
    witness.start (serviceType);

    Registration service {name};
    QVERIFY (service.ok ());
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (witnessFound, name).isEmpty (), 10000);
    QTest::qWait (500);
    QCOMPARE (found.size (), 0);

    // a stopped browser starts again, and is silent again when stopped with
    // its requests open at the daemon
    browser.start (serviceType);
    QTRY_VERIFY_WITH_TIMEOUT (!foundRecords (found, name).isEmpty (), 10000);
    auto const record = foundRecords (found, name).first ();
    browser.stop ();
    found.clear ();
    service.withdraw ();
    QTRY_VERIFY_WITH_TIMEOUT (lostCount (witnessGone, record.id (), record.interfaceIndex) > 0, 10000);
    QTest::qWait (500);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);
  }

  // A second start for the same type asks the daemon for nothing and gives
  // nothing back: the browse that runs goes on.
  Q_SLOT void startTwiceIsOneBrowse ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("before"));
    QTRY_COMPARE (daemon.resolvers.size (), 1);
    daemon.found (daemon.resolvers.at (0));
    QTRY_COMPARE (found.size (), 1);

    browser.start (serviceType);
    QTest::qWait (200);         // time for what a new browse would ask for
    QCOMPARE (daemon.browsers.size (), 1);
    QVERIFY (daemon.freed.isEmpty ());

    // and the daemon's browser is still listened to
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("after"));
    QTRY_COMPARE (daemon.resolvers.size (), 2);
    daemon.found (daemon.resolvers.at (1));
    QTRY_COMPARE (found.size (), 2);
    QCOMPARE (found.at (0).first ().value<ServiceRecord> ().instance, QByteArray {"before"});
    QCOMPARE (found.at (1).first ().value<ServiceRecord> ().instance, QByteArray {"after"});
    QCOMPARE (daemon.browsers.size (), 1);
    QCOMPARE (gone.size (), 0);
    QCOMPARE (failed.size (), 0);
  }

  // A receiver may stop, restart or delete the browser while it is being told
  // about a service.
  Q_SLOT void receiverMayStopRestartAndDelete ()
  {
    if (!noAvahi ().isEmpty ()) QSKIP (qPrintable (noAvahi ()));
    auto const name = uniqueName (" receiver");
    Registration service {name};
    QVERIFY (service.ok ());

    QPointer<ServiceBrowserAvahi> browser {new ServiceBrowserAvahi};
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
    QTRY_VERIFY_WITH_TIMEOUT (!browser, 10000);
    QTest::qWait (500);         // nothing may arrive for the deleted browser
    QCOMPARE (reports, 2);
  }

  Q_SLOT void noDaemonIsAFailure ()
  {
    if (!QDBusConnection::systemBus ().isConnected ()) QSKIP ("there is no D-Bus system bus");
    auto const nobody = QStringLiteral ("org.example.NoSuchAvahi");
    ServiceBrowserAvahi browser {nullptr, QDBusConnection::systemBus (), nobody};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 1, 2000);
    QVERIFY2 (failed.first ().first ().toString ().contains (nobody)
              , qPrintable (failed.first ().first ().toString ()));
    QTest::qWait (300);         // time for a second report
    QCOMPARE (failed.size (), 1);

    browser.start (serviceType);
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 2, 2000);
    QCOMPARE (found.size (), 0);
    QCOMPARE (gone.size (), 0);
  }

  Q_SLOT void noBusIsAFailure ()
  {
    QDBusConnection const nowhere {QStringLiteral ("a connection that was never made")};
    ServiceBrowserAvahi browser {nullptr, nowhere};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QCOMPARE (failed.size (), 1);
    browser.start (serviceType);
    QCOMPARE (failed.size (), 2);
  }

  // Avahi tells of a service once for IPv4 and once for IPv6 on the same
  // interface, and withdraws the two one by one.
  Q_SLOT void lostOnlyAfterTheLastProtocol ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    auto const name = QStringLiteral ("two protocols");

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);

    daemon.item ("ItemNew", 2, 0, name);
    daemon.item ("ItemNew", 2, 1, name);
    daemon.item ("ItemNew", 3, 0, name);  // its resolver never answers
    QTRY_COMPARE (daemon.resolvers.size (), 3);
    daemon.found (daemon.resolvers.at (0));
    daemon.found (daemon.resolvers.at (1));
    QTRY_COMPARE (found.size (), 2);
    auto const record = found.first ().first ().value<ServiceRecord> ();
    QCOMPARE (record.instance, name.toUtf8 ());
    QCOMPARE (record.type, QByteArray {serviceType});
    QCOMPARE (record.domain, QByteArray {"local."});
    QCOMPARE (record.interfaceIndex, 2u);
    QCOMPARE (record.host, QByteArray {"stand-in.local"});
    QCOMPARE (record.address, QByteArray {"192.0.2.7"});
    QCOMPARE (record.port, servicePort);
    QCOMPARE (record.txt, (Txt {{"k", "v"}}));
    QCOMPARE (found.last ().first ().value<ServiceRecord> ().id (), record.id ());
    QCOMPARE (found.last ().first ().value<ServiceRecord> ().interfaceIndex, 2u);

    // the browser gives a resolver back when it has dealt with the removal
    daemon.item ("ItemRemove", 2, 0, name);
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (0).path));
    QCOMPARE (gone.size (), 0);

    daemon.item ("ItemRemove", 3, 0, name);  // was never found: nothing to lose
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (2).path));
    QCOMPARE (gone.size (), 0);

    daemon.item ("ItemRemove", 2, 1, name);
    QTRY_COMPARE (gone.size (), 1);
    QCOMPARE (gone.first ().at (0).toByteArray (), record.id ());
    QCOMPARE (gone.first ().at (1).toUInt (), 2u);
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (1).path));

    daemon.item ("ItemRemove", 2, 1, name);  // a second time: nothing to lose
    QTest::qWait (200);
    QCOMPARE (gone.size (), 1);
    QCOMPARE (found.size (), 2);
    QCOMPARE (failed.size (), 0);
    QCOMPARE (daemon.browsers.size (), 1);
  }

  // The daemon may tell of an object before it has said where the object is.
  Q_SLOT void nothingIsLostBeforeTheAnswer ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    daemon.itemsBeforeTheAnswer = QStringList {QStringLiteral ("early one"), QStringLiteral ("early two")};
    daemon.foundBeforeTheAnswer = true;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (found.size (), 2);
    QCOMPARE (found.at (0).first ().value<ServiceRecord> ().instance, QByteArray {"early one"});
    QCOMPARE (found.at (1).first ().value<ServiceRecord> ().instance, QByteArray {"early two"});
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void txtStringsAsTheyAre ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("strings"));
    QTRY_COMPARE (daemon.resolvers.size (), 1);

    // strings without a key are left out, bytes that are no text are kept
    daemon.found (daemon.resolvers.first ()
                  , {"a=1", "", "=nokey", "b", "c=", "d==", QByteArray {"e=\xff\x00z", 5}, "a=2"});
    QTRY_COMPARE (found.size (), 1);
    auto const txt = found.first ().first ().value<ServiceRecord> ().txt;
    QCOMPARE (txt, (Txt {{"a", "1"}, {"b", QByteArray {}}, {"c", ""}, {"d", "="}
                         , {"e", QByteArray {"\xff\x00z", 3}}, {"a", "2"}}));
    QVERIFY (txt.at (1).second.isNull ());
    QVERIFY (!txt.at (2).second.isNull ());

    // a resolver that stays open tells of a change: the new record replaces the old one
    daemon.found (daemon.resolvers.first (), {});
    QTRY_COMPARE (found.size (), 2);
    QVERIFY (found.last ().first ().value<ServiceRecord> ().txt.isEmpty ());
  }

  Q_SLOT void onlyAnIPv4AddressIsAnAddress_data ()
  {
    QTest::addColumn<QString> ("told");
    QTest::addColumn<QByteArray> ("address");
    QTest::newRow ("IPv4") << QStringLiteral ("198.51.100.200") << QByteArray {"198.51.100.200"};
    QTest::newRow ("IPv6") << QStringLiteral ("2001:db8::7") << QByteArray {};
    QTest::newRow ("IPv4 in IPv6") << QStringLiteral ("::ffff:192.0.2.7") << QByteArray {};
    QTest::newRow ("nothing") << QString {} << QByteArray {};
    QTest::newRow ("a name") << QStringLiteral ("stand-in.local") << QByteArray {};
    QTest::newRow ("too large") << QStringLiteral ("192.0.2.256") << QByteArray {};
    QTest::newRow ("too short") << QStringLiteral ("192.0.2") << QByteArray {};
    QTest::newRow ("more after it") << QStringLiteral ("192.0.2.7 ") << QByteArray {};
  }

  Q_SLOT void onlyAnIPv4AddressIsAnAddress ()
  {
    QFETCH (QString, told);
    QFETCH (QByteArray, address);
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 1, QStringLiteral ("address"));
    QTRY_COMPARE (daemon.resolvers.size (), 1);
    // an IPv4 address is asked for, whatever protocol the report came over
    QCOMPARE (daemon.resolvers.first ().protocol, 1);
    QCOMPARE (daemon.resolvers.first ().addressProtocol, 0);
    QCOMPARE (daemon.resolvers.first ().flags, 0u);

    daemon.found (daemon.resolvers.first (), {"k=v"}, told);
    QTRY_COMPARE (found.size (), 1);
    auto const record = found.first ().first ().value<ServiceRecord> ();
    QCOMPARE (record.address, address);
    QCOMPARE (record.host, QByteArray {"stand-in.local"});
  }

  // A host without an IPv4 address: the resolver that asks for one fails, and
  // the service is listed all the same.
  Q_SLOT void foundWithoutAnAddressWhenThereIsNoIPv4Address ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    auto const name = QStringLiteral ("no IPv4");

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 1, name);
    QTRY_COMPARE (daemon.resolvers.size (), 1);

    daemon.failure (daemon.resolvers.at (0).path, resolverInterface ());
    QTRY_COMPARE (daemon.resolvers.size (), 2);
    QVERIFY (daemon.freed.contains (daemon.resolvers.at (0).path));
    QCOMPARE (daemon.resolvers.at (1).interface, 2);
    QCOMPARE (daemon.resolvers.at (1).protocol, 1);
    QCOMPARE (daemon.resolvers.at (1).name, name);
    QCOMPARE (daemon.resolvers.at (1).addressProtocol, -1);
    QCOMPARE (daemon.resolvers.at (1).flags, 8u);
    QCOMPARE (found.size (), 0);

    daemon.found (daemon.resolvers.at (1), {"k=v"}, QString {});
    QTRY_COMPARE (found.size (), 1);
    auto const record = found.first ().first ().value<ServiceRecord> ();
    QCOMPARE (record.instance, name.toUtf8 ());
    QCOMPARE (record.host, QByteArray {"stand-in.local"});
    QCOMPARE (record.port, servicePort);
    QVERIFY (record.address.isEmpty ());

    daemon.item ("ItemRemove", 2, 1, name);
    QTRY_COMPARE (gone.size (), 1);
    QCOMPARE (gone.first ().at (0).toByteArray (), record.id ());
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (1).path));
    QCOMPARE (failed.size (), 0);
  }

  // Of one service on one interface, the report over IPv6 often comes without
  // an IPv4 address and after the one over IPv4. It must not take away the
  // address that is known for the same host.
  Q_SLOT void theOtherProtocolsAddressIsKept ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    auto const name = QStringLiteral ("two protocols");

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, name);
    daemon.item ("ItemNew", 2, 1, name);
    daemon.item ("ItemNew", 3, 1, name);  // another interface: nothing is known there
    QTRY_COMPARE (daemon.resolvers.size (), 3);

    daemon.found (daemon.resolvers.at (0), {"k=v"}, QStringLiteral ("192.0.2.7"));
    daemon.failure (daemon.resolvers.at (1).path, resolverInterface ());
    daemon.failure (daemon.resolvers.at (2).path, resolverInterface ());
    QTRY_COMPARE (daemon.resolvers.size (), 5);
    daemon.found (daemon.resolvers.at (3), {"k=v"}, QString {});
    daemon.found (daemon.resolvers.at (4), {"k=v"}, QString {});
    QTRY_COMPARE (found.size (), 3);
    QCOMPARE (found.at (0).first ().value<ServiceRecord> ().address, QByteArray {"192.0.2.7"});
    QCOMPARE (found.at (1).first ().value<ServiceRecord> ().interfaceIndex, 2u);
    QCOMPARE (found.at (1).first ().value<ServiceRecord> ().address, QByteArray {"192.0.2.7"});
    QCOMPARE (found.at (2).first ().value<ServiceRecord> ().interfaceIndex, 3u);
    QVERIFY (found.at (2).first ().value<ServiceRecord> ().address.isEmpty ());
  }

  Q_SLOT void aFailedResolveConcernsOneService ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("broken"));
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("sound"));
    QTRY_COMPARE (daemon.resolvers.size (), 2);

    // with and then without an address, and not a third time
    daemon.failure (daemon.resolvers.at (0).path, resolverInterface ());
    QTRY_COMPARE (daemon.resolvers.size (), 3);
    QCOMPARE (daemon.resolvers.at (2).name, QStringLiteral ("broken"));
    daemon.failure (daemon.resolvers.at (2).path, resolverInterface ());
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (2).path));
    QVERIFY (daemon.freed.contains (daemon.resolvers.at (0).path));
    daemon.found (daemon.resolvers.at (1));
    QTRY_COMPARE (found.size (), 1);
    QCOMPARE (found.first ().first ().value<ServiceRecord> ().instance, QByteArray {"sound"});
    QCOMPARE (daemon.resolvers.size (), 3);

    daemon.item ("ItemRemove", 2, 0, QStringLiteral ("broken"));
    daemon.item ("ItemRemove", 2, 0, QStringLiteral ("sound"));
    QTRY_COMPARE (gone.size (), 1);
    QVERIFY (gone.first ().at (0).toByteArray ().startsWith ("sound\n"));
    QCOMPARE (daemon.freed.count (daemon.resolvers.at (0).path), 1);
    QCOMPARE (daemon.freed.count (daemon.resolvers.at (2).path), 1);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void browsingEndsWithTheDaemon_data ()
  {
    QTest::addColumn<bool> ("leaves");
    QTest::newRow ("the daemon says that browsing failed") << false;
    QTest::newRow ("the daemon leaves the bus") << true;
  }

  Q_SLOT void browsingEndsWithTheDaemon ()
  {
    QFETCH (bool, leaves);
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy gone {&browser, &ServiceBrowser::serviceLost};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("one"));
    QTRY_COMPARE (daemon.resolvers.size (), 1);
    daemon.found (daemon.resolvers.first ());
    QTRY_COMPARE (found.size (), 1);

    if (leaves)
      {
        bench.leave ();
      }
    else
      {
        daemon.failure (daemon.browsers.first (), browserInterface ());
      }
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 1, 2000);
    QVERIFY (!failed.first ().first ().toString ().isEmpty ());
    QTest::qWait (300);         // time for a second report
    QCOMPARE (failed.size (), 1);
    QCOMPARE (found.size (), 1);
    QCOMPARE (gone.size (), 0);

    // stopped by the failure, so that the same type can be started again
    browser.start (serviceType);
    if (leaves)
      {
        QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 2, 2000);
      }
    else
      {
        QTRY_COMPARE (daemon.browsers.size (), 2);
        QVERIFY (daemon.freed.contains (daemon.browsers.first ()));
        QVERIFY (daemon.freed.contains (daemon.resolvers.first ().path));
        QCOMPARE (failed.size (), 1);
      }
  }

  Q_SLOT void aReceiverOfFailedMayDeleteTheBrowser_data ()
  {
    QTest::addColumn<QString> ("failure");
    QTest::newRow ("there is no daemon") << QStringLiteral ("none");
    QTest::newRow ("the daemon says that browsing failed") << QStringLiteral ("says");
    QTest::newRow ("the daemon leaves the bus") << QStringLiteral ("leaves");
  }

  Q_SLOT void aReceiverOfFailedMayDeleteTheBrowser ()
  {
    QFETCH (QString, failure);
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    auto const none = failure == QLatin1String {"none"};

    QPointer<ServiceBrowserAvahi> browser {
      new ServiceBrowserAvahi {nullptr, bench.client
                               , none ? QStringLiteral ("org.example.NoSuchAvahi") : bench.daemonService ()}};
    int failures {0};
    connect (browser, &ServiceBrowser::failed, this, [&] {
        ++failures;
        delete browser;
      });
    browser->start (serviceType);
    if (!none)
      {
        QTRY_COMPARE (daemon.browsers.size (), 1);
        daemon.item ("ItemNew", 2, 0, QStringLiteral ("one"));
        QTRY_COMPARE (daemon.resolvers.size (), 1);
        if (failure == QLatin1String {"leaves"})
          {
            bench.leave ();
          }
        else
          {
            daemon.failure (daemon.browsers.first (), browserInterface ());
          }
      }
    QTRY_VERIFY_WITH_TIMEOUT (!browser, 2000);
    QTest::qWait (200);         // nothing may arrive for the deleted browser
    QCOMPARE (failures, 1);
  }

  Q_SLOT void whatWasMadeIsGivenBack_data ()
  {
    QTest::addColumn<QString> ("ending");
    QTest::newRow ("stop") << QStringLiteral ("stop");
    QTest::newRow ("restart") << QStringLiteral ("restart");
    QTest::newRow ("delete") << QStringLiteral ("delete");
  }

  // Also the objects that the daemon names only after the browser has ended.
  Q_SLOT void whatWasMadeIsGivenBack ()
  {
    QFETCH (QString, ending);
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    QPointer<ServiceBrowserAvahi> browser {
      new ServiceBrowserAvahi {nullptr, bench.client, bench.daemonService ()}};
    int reports {0};
    int failures {0};
    connect (browser, &ServiceBrowser::serviceFound, this, [&reports] {++reports;});
    connect (browser, &ServiceBrowser::serviceLost, this, [&reports] {++reports;});
    connect (browser, &ServiceBrowser::failed, this, [&failures] {++failures;});
    browser->start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("answered"));
    QTRY_COMPARE (daemon.resolvers.size (), 1);
    daemon.answers = false;
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("open"));
    QTRY_COMPARE (daemon.resolvers.size (), 2);

    if (ending == QLatin1String {"delete"})
      {
        delete browser;
      }
    else
      {
        browser->stop ();
        if (ending == QLatin1String {"restart"}) browser->start (serviceType);
      }
    QTRY_VERIFY (daemon.freed.contains (daemon.browsers.at (0)));
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (0).path));
    QVERIFY (!daemon.freed.contains (daemon.resolvers.at (1).path));

    // late answers, and late news of what was given back
    daemon.found (daemon.resolvers.at (0));
    daemon.found (daemon.resolvers.at (1));
    daemon.answerNow ();
    QTRY_VERIFY (daemon.freed.contains (daemon.resolvers.at (1).path));
    if (ending == QLatin1String {"restart"})
      {
        // the answer to the second browse was kept back too
        QTRY_COMPARE (daemon.browsers.size (), 2);
        daemon.item ("ItemNew", 2, 0, QStringLiteral ("new"));
        QTRY_COMPARE (daemon.resolvers.size (), 3);
        QCOMPARE (daemon.resolvers.at (2).name, QStringLiteral ("new"));
        daemon.found (daemon.resolvers.at (2));
        QTRY_COMPARE (reports, 1);
        QVERIFY (!daemon.freed.contains (daemon.browsers.at (1)));
      }
    QTest::qWait (200);
    QCOMPARE (reports, ending == QLatin1String {"restart"} ? 1 : 0);
    QCOMPARE (failures, 0);
    delete browser;
  }

  Q_SLOT void stoppedBeforeTheFirstAnswer ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;
    daemon.itemsBeforeTheAnswer = QStringList {QStringLiteral ("early")};
    daemon.answers = false;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy found {&browser, &ServiceBrowser::serviceFound};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};

    // before the bus has said who the daemon is: nothing is asked of the daemon
    browser.start (serviceType);
    browser.stop ();
    QTest::qWait (300);
    QCOMPARE (daemon.browsers.size (), 0);

    // before the daemon has named its browser: that is given back when it is named
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    browser.stop ();
    daemon.answerNow ();
    QTRY_VERIFY (daemon.freed.contains (daemon.browsers.first ()));
    QTest::qWait (200);
    QCOMPARE (daemon.resolvers.size (), 0);
    QCOMPARE (found.size (), 0);
    QCOMPARE (failed.size (), 0);
  }

  Q_SLOT void aFloodIsBounded ()
  {
    Bench bench {ownBusAddress_};
    if (!bench.ok ()) QSKIP ("a D-Bus daemon of this test's own cannot be started");
    auto& daemon = bench.standIn;

    ServiceBrowserAvahi browser {nullptr, bench.client, bench.daemonService ()};
    QSignalSpy failed {&browser, &ServiceBrowser::failed};
    browser.start (serviceType);
    QTRY_COMPARE (daemon.browsers.size (), 1);
    auto const limit = ServiceBrowserAvahi::maximumInstances;
    for (int index = 0; index < limit + 50; ++index)
      {
        daemon.item ("ItemNew", 2, 0, QStringLiteral ("flood %1").arg (index));
      }
    QTRY_COMPARE (daemon.resolvers.size (), limit);
    QTest::qWait (300);
    QCOMPARE (daemon.resolvers.size (), limit);

    // room again when one of them goes
    daemon.item ("ItemRemove", 2, 0, QStringLiteral ("flood 0"));
    daemon.item ("ItemNew", 2, 0, QStringLiteral ("after the flood"));
    QTRY_COMPARE (daemon.resolvers.size (), limit + 1);
    QCOMPARE (failed.size (), 0);
  }

private:
  QProcess ownBus_;
  QString ownBusAddress_;
};

QTEST_GUILESS_MAIN (TestServiceBrowserAvahi)

#include "test_service_browser_avahi.moc"
