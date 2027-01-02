// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include <QHostAddress>
#include <QSignalSpy>
#include <QUrl>

#include "Network/ServiceBrowser.hpp"
#include "Network/TciServerList.hpp"

namespace
{
  ServiceRecord svc (QByteArray name, QByteArray host, quint16 port, QByteArray address = {})
  {
    ServiceRecord record;
    record.instance = name;
    record.type = "_tci._tcp";
    record.domain = "local.";
    record.host = host;
    record.port = port;
    record.address = address;
    return record;
  }

  // one report of a server, as a browser gives it for one interface
  void find (TciServerList& list, ServiceRecord record, quint32 interface_index)
  {
    record.interfaceIndex = interface_index;
    list.found (record);
  }

  void lose (TciServerList& list, QByteArray const& name, quint32 interface_index)
  {
    list.lost (svc (name, {}, 0).id (), interface_index);
  }

  QHostAddress ip (char const * text)
  {
    return QHostAddress {QString::fromLatin1 (text)};
  }

  class StubBrowser
    : public ServiceBrowser
  {
  public:
    void start (QString const&) override {}
    void stop () override {}
  };
}

class TestTciServerList
  : public QObject
{
  Q_OBJECT

  Q_SLOT void serviceTypeIsTci ()
  {
    QCOMPARE (TciServerList::serviceType (), QString {"_tci._tcp"});
  }

  Q_SLOT void oneEntryPerServerAcrossInterfaces ()
  { // found on interfaces 4 and 7 with the same address: one entry; it goes only after the last
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("Bridge on shack", "shack.local.", 40001, "192.168.1.50"), 4);
    find (list, svc ("Bridge on shack", "shack.local.", 40001, "192.168.1.50"), 7);
    QCOMPARE (list.entries ().size (), 1); QCOMPARE (changed.count (), 1);
    lose (list, "Bridge on shack", 4);
    QCOMPARE (list.entries ().size (), 1); QCOMPARE (changed.count (), 1);
    lose (list, "Bridge on shack", 7);
    QCOMPARE (list.entries ().size (), 0); QCOMPARE (changed.count (), 2);
  }

  Q_SLOT void pickWritesAddressAndPort ()
  {
    TciServerList list;
    find (list, svc ("Bridge on shack", "shack.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("SDR (shack)", "shack.local.", 50001, "10.0.0.7"), 1);
    QCOMPARE (list.entries ().at (0).text, QString {"Bridge on shack"});
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
    QCOMPARE (list.entries ().at (0).toolTip, QString {"192.168.1.50:40001"});
    QCOMPARE (list.entries ().at (0).id, svc ("Bridge on shack", {}, 0).id ());
    QCOMPARE (list.entries ().at (1).endpoint, QString {"10.0.0.7:50001"});
  }

  Q_SLOT void pickWritesHostWhenThereIsNoIpv4Address ()
  { // no addresses, and an IPv6 address alone, both give the host name without its final dot
    TciServerList list;
    find (list, svc ("A", "shack.local.", 40001), 1);
    find (list, svc ("B", "six.local.", 40001, "fe80::1"), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"shack.local:40001"});
    QCOMPARE (list.entries ().at (1).endpoint, QString {"six.local:40001"});
  }

  Q_SLOT void preferredAddressIsTheFirstThatIsNotLinkLocal ()
  { // the addresses come in the order of their interfaces
    using L = QList<QHostAddress>;
    QCOMPARE (TciServerList::preferredAddress (L {ip ("169.254.3.4"), ip ("192.168.1.50"), ip ("127.0.0.1"), ip ("10.0.0.9")}), ip ("192.168.1.50"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("192.168.1.50"), ip ("10.0.0.9")}), ip ("192.168.1.50"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("10.0.0.9"), ip ("192.168.1.50")}), ip ("10.0.0.9"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("127.0.0.1"), ip ("192.168.1.50")}), ip ("127.0.0.1"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("192.168.1.50"), ip ("127.0.0.1")}), ip ("192.168.1.50"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("169.254.3.4"), ip ("127.0.0.1")}), ip ("127.0.0.1"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("169.254.3.4"), ip ("169.254.1.2")}), ip ("169.254.3.4"));
    QCOMPARE (TciServerList::preferredAddress (L {ip ("127.0.0.1")}), ip ("127.0.0.1"));
    QVERIFY (TciServerList::preferredAddress (L {}).isNull ());
    QVERIFY (TciServerList::preferredAddress (L {ip ("fe80::1"), ip ("2001:db8::1")}).isNull ());
    for (auto const * text : {"0.0.0.0", "224.0.0.251", "255.255.255.255"}) // no server has one of these
      {
        auto const unusable = ip (text);
        QVERIFY2 (TciServerList::preferredAddress (L {unusable}).isNull (), text);
        for (auto const * usable : {"192.168.1.50", "169.254.3.4", "127.0.0.1"})
          {
            QCOMPARE (TciServerList::preferredAddress (L {unusable, ip (usable)}), ip (usable));
            QCOMPARE (TciServerList::preferredAddress (L {ip (usable), unusable}), ip (usable));
          }
      }
  }

  Q_SLOT void addressIsThatOfTheLowestInterface ()
  { // interface 7 reports 10.0.0.5, then interface 4 reports 192.168.1.50: the entry writes that of 4; when 4 goes, that of 7
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "s.local.", 40001, "10.0.0.5"), 7);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"10.0.0.5:40001"}); QCOMPARE (changed.count (), 1);
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 4);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"}); QCOMPARE (changed.count (), 2);
    lose (list, "S", 4);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"10.0.0.5:40001"}); QCOMPARE (changed.count (), 3);
  }

  Q_SLOT void serverOnThisComputerIsWrittenAsLoopback ()
  { // seen on a network interface and on the loopback interface, which has the lowest number
    TciServerList list;
    find (list, svc ("S", "mac.local.", 40001, "192.168.1.9"), 14);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.9:40001"});
    find (list, svc ("S", "mac.local.", 40001, "127.0.0.1"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"127.0.0.1:40001"});
    QCOMPARE (list.entries ().at (0).toolTip, QString {"127.0.0.1:40001"});
    lose (list, "S", 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.9:40001"});
  }

  Q_SLOT void linkLocalAddressIsPassedOverForALaterInterface ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "169.254.3.4"), 4);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"169.254.3.4:40001"});
    find (list, svc ("S", "s.local.", 40001, "169.254.1.2"), 7);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"169.254.3.4:40001"}); // all link-local: the lowest interface
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 9);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
    find (list, svc ("S", "s.local.", 40001), 2); // an interface without an address is passed over too
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
  }

  Q_SLOT void portIsThatOfTheMostRecentReport ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 7);
    find (list, svc ("S", "s.local.", 50001, "192.168.1.50"), 4);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:50001"});
    find (list, svc ("S", "s.local.", 40002, "192.168.1.50"), 7);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40002"});
  }

  // The system may withdraw a host's address a moment before the service itself.
  Q_SLOT void addressIsKeptWhenReportedWithoutOne ()
  {
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "s.local.", 40001), 1);
    find (list, svc ("S", "s.local.", 40001), 1); // and not only once
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
    QCOMPARE (changed.count (), 1);
    find (list, svc ("S", "s.local.", 40001, "192.168.1.60"), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.60:40001"});
  }

  Q_SLOT void keptAddressTakesTheNewPort ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "S.local.", 50001), 1); // the same host: case does not matter
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:50001"});
  }

  Q_SLOT void keptAddressDoesNotDependOnTheFinalDotOfTheHost ()
  {
    TciServerList list;
    find (list, svc ("S", "shack.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "shack.local", 40002), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40002"});
    find (list, svc ("S", "shack.local.", 40003), 1); // and the other way round
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40003"});
  }

  Q_SLOT void keptAddressExcusesABadHost ()
  {
    TciServerList list;
    find (list, svc ("S", "a b.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "a b.local.", 50001), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:50001"});
  }

  Q_SLOT void otherHostForgetsTheAddress ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "newhost.local.", 40001), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"newhost.local:40001"});
    find (list, svc ("S", "s.local.", 40001), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"s.local:40001"});
  }

  Q_SLOT void removalForgetsTheAddress ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    lose (list, "S", 1);
    find (list, svc ("S", "s.local.", 40001), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"s.local:40001"});
  }

  Q_SLOT void clearForgetsTheAddress ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    list.clear ();
    find (list, svc ("S", "s.local.", 40001), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"s.local:40001"});
  }

  Q_SLOT void keptAddressIsChosenAmongAllInterfaces ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 7);
    find (list, svc ("S", "s.local.", 40001, "10.0.0.5"), 4);
    find (list, svc ("S", "s.local.", 40001), 4);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"10.0.0.5:40001"});
    lose (list, "S", 4); // forgets what that interface had reported
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
  }

  Q_SLOT void twoNamesForOneAddressAreTwoEntries ()
  {
    TciServerList list;
    find (list, svc ("A", "mac.local.", 40001, "192.168.1.9"), 1);
    find (list, svc ("B", "mac.local.", 40001, "192.168.1.9"), 1);
    QCOMPARE (list.entries ().size (), 2);
  }

  Q_SLOT void entriesAreSortedWithoutCase ()
  {
    TciServerList list;
    for (auto const * name : {"beta", "Alpha", "gamma"})
      {
        find (list, svc (name, "mac.local.", 40001, "192.168.1.9"), 1);
      }
    QCOMPARE (list.entries ().size (), 3);
    QCOMPARE (list.entries ().at (0).text, QString {"Alpha"});
    QCOMPARE (list.entries ().at (1).text, QString {"beta"});
    QCOMPARE (list.entries ().at (2).text, QString {"gamma"});
  }

  Q_SLOT void nameWithMarkupIsKeptAsText ()
  {
    TciServerList list;
    find (list, svc ("<b>x</b> & \"q\"", "mac.local.", 40001, "192.168.1.9"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).text, QString {"<b>x</b> & \"q\""});
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.9:40001"});
  }

  Q_SLOT void nameWithOuterSpacesIsKeptAsAnnounced ()
  {
    TciServerList list;
    find (list, svc (" shack ", "mac.local.", 40001, "192.168.1.9"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).text, QString {" shack "});
  }

  Q_SLOT void nameWithZeroWidthNonJoinerIsKept ()
  { // U+200C is ordinary in Persian
    QByteArray const name {"a\xe2\x80\x8c" "b"};
    TciServerList list;
    find (list, svc (name, "mac.local.", 40001, "192.168.1.9"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).text, QString::fromUtf8 (name));
  }

  Q_SLOT void hostCaseIsKeptAsAnnounced ()
  {
    QCOMPARE (TciServerList::hostText ("SHACK.local.", 40001), QString {"SHACK.local:40001"});
  }

  Q_SLOT void acceptedHostTextParsesBack ()
  {
    for (auto const * host : {"shack.local.", "tci-192-168-1-50.local.", "radio.example.com", "my_host.local."})
      {
        auto const text = TciServerList::hostText (host, 40001);
        QUrl u {"ws://" + text};
        auto expected = QString::fromLatin1 (host);
        if (expected.endsWith ('.')) expected.chop (1);
        QCOMPARE (u.host ().toLower (), expected.toLower ());
        QCOMPARE (u.port (), 40001);
      }
  }

  Q_SLOT void writtenAddressParsesBack ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    QUrl u {"ws://" + list.entries ().at (0).endpoint};
    QCOMPARE (u.host (), QString {"192.168.1.50"});
    QCOMPARE (u.port (), 40001);
  }

  Q_SLOT void foundAgainReplacesTheAddress ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    find (list, svc ("S", "s.local.", 50001, "192.168.1.60"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.60:50001"});
  }

  Q_SLOT void listIsCappedAt64 ()
  {
    TciServerList list;
    auto const found = [&list] (int n) {
      find (list, svc ("server " + QByteArray::number (n), "mac.local.", 40001, "192.168.1.9"), 1);
    };
    for (int n = 0; n < 70; ++n) found (n);
    QCOMPARE (list.entries ().size (), 64);
    lose (list, "server 0", 1);
    QCOMPARE (list.entries ().size (), 63);
    found (100);
    QCOMPARE (list.entries ().size (), 64);
  }

  Q_SLOT void listedServerIsUpdatedWhileTheListIsFull ()
  {
    TciServerList list;
    for (int n = 0; n < 64; ++n)
      {
        find (list, svc ("server " + QByteArray::number (n), "mac.local.", 40001, "192.168.1.9"), 1);
      }
    find (list, svc ("server 0", "mac.local.", 50001, "192.168.1.9"), 1);
    QCOMPARE (list.entries ().size (), 64);
    QCOMPARE (list.entries ().at (0).text, QString {"server 0"});
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.9:50001"});
  }

  Q_SLOT void badRecordLeavesAListedServerAsItWas ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "s.local.", 0, "192.168.1.60"), 1);
    find (list, svc ("S", "a b.local.", 50001), 1);
    QCOMPARE (changed.count (), 0);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
  }

  Q_SLOT void clearForgetsEverything ()
  {
    TciServerList list;
    find (list, svc ("S", "s.local.", 40001, "192.168.1.50"), 1);
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    list.clear ();
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 1);
    lose (list, "never found", 1);
    lose (list, "S", 1);
    list.clear ();
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 1);
  }

  Q_SLOT void hostIsNotLookedAtWhenThereIsAnAddress ()
  {
    TciServerList list;
    find (list, svc ("S", "a b.local.", 40001, "192.168.1.50"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
  }

  Q_SLOT void badRecordsAreDropped_data ()
  {
    QTest::addColumn<QByteArray> ("name");
    QTest::addColumn<QByteArray> ("host");
    QTest::addColumn<quint16> ("port");
    QTest::addColumn<QByteArray> ("address");

    QByteArray const name {"S"};
    QByteArray const host {"s.local."};
    quint16 const port {40001};
    QByteArray const address {"192.168.1.50"};
    QByteArray const none;

    QTest::newRow ("empty name") << QByteArray {} << host << port << address;
    QTest::newRow ("name of one space") << QByteArray {" "} << host << port << address;
    QTest::newRow ("name of three spaces") << QByteArray {"   "} << host << port << address;
    QTest::newRow ("control character in name") << QByteArray {"a\x07" "b"} << host << port << address;
    QTest::newRow ("line separator in name") << QByteArray {"a\xe2\x80\xa8" "b"} << host << port << address;
    QTest::newRow ("paragraph separator in name") << QByteArray {"a\xe2\x80\xa9" "b"} << host << port << address;
    QTest::newRow ("left-to-right mark in name") << QByteArray {"a\xe2\x80\x8e" "b"} << host << port << address;
    QTest::newRow ("right-to-left override in name") << QByteArray {"a\xe2\x80\xae" "b"} << host << port << address;
    QTest::newRow ("right-to-left isolate in name") << QByteArray {"a\xe2\x81\xa7" "b"} << host << port << address;
    QTest::newRow ("name not UTF-8") << QByteArray {"\xff\xfe"} << host << port << address;
    QTest::newRow ("name of 64 bytes") << QByteArray (64, 'n') << host << port << address;
    QTest::newRow ("port 0") << name << host << quint16 {0} << address;

    QTest::newRow ("empty host") << name << QByteArray {} << port << none;
    QTest::newRow ("host of one dot") << name << QByteArray {"."} << port << none;
    QTest::newRow ("host of 254 bytes") << name
      << QByteArray (63, 'a') + '.' + QByteArray (63, 'b') + '.' + QByteArray (63, 'c') + '.' + QByteArray (62, 'd')
      << port << none;
    QTest::newRow ("host with @") << name << QByteArray {"a@b.local."} << port << none;
    QTest::newRow ("host with #") << name << QByteArray {"a#b.local."} << port << none;
    QTest::newRow ("host with ?") << name << QByteArray {"a?b.local."} << port << none;
    QTest::newRow ("host with %") << name << QByteArray {"a%62.local."} << port << none;
    QTest::newRow ("host with backslash") << name << QByteArray {"a\\b.local."} << port << none;
    QTest::newRow ("host with slash") << name << QByteArray {"a/b.local."} << port << none;
    QTest::newRow ("host with space") << name << QByteArray {"a b.local."} << port << none;
    QTest::newRow ("host with colon") << name << QByteArray {"a:b.local."} << port << none;
    QTest::newRow ("bracketed IPv6 host") << name << QByteArray {"[::1]"} << port << none;
    QTest::newRow ("host not ASCII") << name << QByteArray {"b\xc3\xbc" "cher.local."} << port << none;
    QTest::newRow ("host 0.0.0.0") << name << QByteArray {"0.0.0.0."} << port << none;
    QTest::newRow ("host is a multicast address") << name << QByteArray {"224.0.0.251."} << port << none;
    QTest::newRow ("host is nearly an address") << name << QByteArray {"192.168.1.999."} << port << none;
    QTest::newRow ("host is an address") << name << QByteArray {"10.0.0.1."} << port << none;
    QTest::newRow ("host is an address with two final dots") << name << QByteArray {"10.0.0.1.."} << port << none;
    QTest::newRow ("host is an address in hex") << name << QByteArray {"0x7f000001."} << port << none;
    QTest::newRow ("host is an address ending in hex") << name << QByteArray {"10.0.0.0x1."} << port << none;
    QTest::newRow ("host is an address with octal") << name << QByteArray {"0177.0.0.1."} << port << none;
    QTest::newRow ("host with markup") << name << QByteArray {"<b>x.local."} << port << none;
    QTest::newRow ("host with &") << name << QByteArray {"a&b.local."} << port << none;
    QTest::newRow ("control character in host") << name << QByteArray {"a\x07" "b.local."} << port << none;
  }

  Q_SLOT void badRecordsAreDropped ()
  {
    QFETCH (QByteArray, name);
    QFETCH (QByteArray, host);
    QFETCH (quint16, port);
    QFETCH (QByteArray, address);

    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc (name, host, port, address), 1);
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 0);
  }

  Q_SLOT void longestNameAndHostAreAccepted ()
  {
    TciServerList list;
    find (list, svc (QByteArray (63, 'n'), "s.local.", 40001, "192.168.1.50"), 1);
    QCOMPARE (list.entries ().size (), 1);
    auto const host = QByteArray (63, 'a') + '.' + QByteArray (63, 'b') + '.' + QByteArray (63, 'c') + '.' + QByteArray (61, 'd');
    QCOMPARE (host.size (), 253);
    QCOMPARE (TciServerList::hostText (host + '.', 40001), QString::fromLatin1 (host) + ":40001");
  }

  Q_SLOT void escapedHostWithoutAnAddressIsDropped ()
  {
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "my\\032host.local.", 40001), 1);
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 0);
  }

  Q_SLOT void secondReportWithAddressReplacesFirst ()
  {
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "shack.local.", 40001), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"shack.local:40001"});
    find (list, svc ("S", "shack.local.", 40001, "192.168.1.50"), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
    QCOMPARE (list.entries ().at (0).toolTip, QString {"192.168.1.50:40001"});
    QCOMPARE (changed.count (), 2);
  }

  Q_SLOT void unusableAddressCountsAsNone_data ()
  {
    QTest::addColumn<QByteArray> ("address");
    for (auto const * text : {"0.0.0.0", "224.0.0.251", "255.255.255.255", "fe80::1", "::ffff:192.168.1.50", "shack"})
      {
        QTest::newRow (text) << QByteArray {text};
      }
  }

  Q_SLOT void unusableAddressCountsAsNone ()
  {
    QFETCH (QByteArray, address);
    TciServerList list;
    find (list, svc ("S", "shack.local.", 40001, address), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"shack.local:40001"});
  }

  // a report is judged by its own interface
  Q_SLOT void badHostIsDroppedAlsoWhenAnotherInterfaceHasAnAddress ()
  {
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    find (list, svc ("S", "shack.local.", 40001, "192.168.1.50"), 4);
    find (list, svc ("S", "bad host.local.", 50001), 5);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().at (0).endpoint, QString {"192.168.1.50:40001"});
    QCOMPARE (changed.count (), 1);
    lose (list, "S", 4);
    QVERIFY (list.entries ().isEmpty ());
    for (int n = 0; n < TciServerList::maximumEntries; ++n) // the dropped report has not taken a place
      {
        find (list, svc ("server " + QByteArray::number (n), "shack.local.", 40001, "192.168.1.9"), 1);
      }
    QCOMPARE (list.entries ().size (), TciServerList::maximumEntries);
  }

  Q_SLOT void recordsOfAnotherTypeAreIgnored ()
  {
    TciServerList list;
    QSignalSpy changed {&list, &TciServerList::entriesChanged};
    auto other = svc ("S", "shack.local.", 40001, "192.168.1.50");
    other.type = "_http._tcp";
    list.found (other);
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 0);

    auto ours = svc ("S", "shack.local.", 40001, "192.168.1.50");
    ours.type = "_TCI._tcp."; // the same type: neither case nor a final dot matters
    list.found (ours);
    list.lost (other.id (), 0);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (changed.count (), 1);
  }

  Q_SLOT void setBrowserConnectsAndDisconnects ()
  {
    StubBrowser browser;
    TciServerList list;
    list.setBrowser (&browser);
    Q_EMIT browser.serviceFound (svc ("A", "shack.local.", 40001));
    QCOMPARE (list.entries ().size (), 1);
    Q_EMIT browser.serviceLost (svc ("A", {}, 0).id (), 0);
    QVERIFY (list.entries ().isEmpty ());
    list.setBrowser (nullptr);
    Q_EMIT browser.serviceFound (svc ("B", "shack.local.", 40001));
    QVERIFY (list.entries ().isEmpty ());
  }
};

QTEST_GUILESS_MAIN (TestTciServerList)

#include "test_tci_server_list.moc"
