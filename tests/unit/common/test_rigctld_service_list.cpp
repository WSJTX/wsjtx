// SPDX-License-Identifier: GPL-3.0-or-later
#include <QSignalSpy>
#include <QtTest>

#include "Network/RigctldServiceList.hpp"
#include "FakeServiceBrowser.hpp"

namespace
{
  using Txt = QList<QPair<QByteArray, QByteArray>>;

  ServiceRecord record (QByteArray const& name, QByteArray const& host, quint16 port
                        , Txt const& txt = {}, quint32 interfaceIndex = 1)
  {
    ServiceRecord result;
    result.instance = name;
    result.type = "_rigctld._tcp";
    result.domain = "local.";
    result.interfaceIndex = interfaceIndex;
    result.host = host;
    result.port = port;
    result.txt = txt;
    return result;
  }

  ServiceRecord daemon (QByteArray const& name, Txt const& txt = {}, quint32 interfaceIndex = 1)
  {
    return record (name, "shack.local.", 4532, txt, interfaceIndex);
  }

  ServiceRecord withAddress (ServiceRecord record, QByteArray const& address)
  {
    record.address = address;
    return record;
  }

  // TXT data of the given total size: key, one byte, value
  Txt txtOfSize (int size)
  {
    return {{"k", QByteArray (size - 2, 'v')}};
  }
}

class TestRigctldServiceList : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void serviceType ()
  {
    QCOMPARE (RigctldServiceList::serviceType (), QString {"_rigctld._tcp"});
  }

  Q_SLOT void oneDaemonOneEntry ()
  {
    RigctldServiceList list;
    auto const first = daemon ("Dummy", {}, 1);
    list.found (first);
    list.found (daemon ("Dummy", {}, 2));
    list.found (daemon ("Dummy", {}, 2));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().id, first.id ());
    list.lost (first.id (), 3);
    QCOMPARE (list.entries ().size (), 1);
    list.lost (first.id (), 1);
    QCOMPARE (list.entries ().size (), 1);
    list.lost (first.id (), 2);
    QCOMPARE (list.entries ().size (), 0);
  }

  Q_SLOT void textAndEndpoint ()
  {
    RigctldServiceList list;
    list.found (record ("Hamlib Dummy (Mac)", "Shack-Mac.local.", 4532));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().text, QString {"Hamlib Dummy (Mac)"});
    QCOMPARE (list.entries ().first ().endpoint, QString {"Shack-Mac.local:4532"});
  }

  Q_SLOT void hints_data ()
  {
    QTest::addColumn<Txt> ("txt");
    QTest::addColumn<QString> ("hints");

    QTest::newRow ("all") << Txt {{"streams", "AUDIO_RX,AUDIO_TX,IQ_RX,IQ_TX"}} << QStringLiteral (" \u2014 audio, I/Q");
    QTest::newRow ("receive") << Txt {{"streams", "AUDIO_RX"}} << QStringLiteral (" \u2014 receive audio");
    QTest::newRow ("transmit") << Txt {{"streams", "AUDIO_TX"}} << QStringLiteral (" \u2014 transmit audio");
    QTest::newRow ("IQ") << Txt {{"streams", "IQ_RX"}} << QStringLiteral (" \u2014 I/Q");
    QTest::newRow ("IQ transmit only") << Txt {{"streams", "IQ_TX"}} << QString {};
    QTest::newRow ("none") << Txt {{"streams", "NONE"}} << QStringLiteral (" \u2014 no streams");
    QTest::newRow ("no key") << Txt {} << QString {};
    QTest::newRow ("password") << Txt {{"streams", "AUDIO_RX,AUDIO_TX"}, {"auth", "password"}}
                              << QStringLiteral (" \u2014 audio, needs password");
    QTest::newRow ("password first") << Txt {{"AUTH", "password"}, {"streams", "IQ_RX"}}
                                    << QStringLiteral (" \u2014 I/Q, needs password");
    QTest::newRow ("other auth") << Txt {{"auth", "none"}} << QString {};
    QTest::newRow ("key case") << Txt {{"Streams", "AUDIO_RX"}} << QStringLiteral (" \u2014 receive audio");
    QTest::newRow ("first key counts") << Txt {{"streams", "AUDIO_RX"}, {"STREAMS", "AUDIO_TX"}}
                                      << QStringLiteral (" \u2014 receive audio");
  }

  Q_SLOT void hints ()
  {
    QFETCH (Txt, txt);
    QFETCH (QString, hints);

    RigctldServiceList list;
    list.found (daemon ("Dummy", txt));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().text, QString {"Dummy"} + hints);
  }

  Q_SLOT void toolTipIsEscapedRichText ()
  {
    RigctldServiceList list;
    list.found (daemon ("Dummy", {{"rig", "<b>x</b>&\""}, {"streams", "<i>"}}));
    auto const toolTip = list.entries ().first ().toolTip;
    QCOMPARE (toolTip, QString {"<qt>Radio: &lt;b&gt;x&lt;/b&gt;&amp;&quot;<br>"
                                "Server: shack.local:4532<br>"
                                "Streams: &lt;i&gt;</qt>"});
  }

  Q_SLOT void toolTipWithoutKeys ()
  {
    RigctldServiceList list;
    list.found (daemon ("Dummy"));
    QCOMPARE (list.entries ().first ().toolTip, QString {"<qt>Server: shack.local:4532</qt>"});
  }

  Q_SLOT void passwordLineInToolTip ()
  {
    RigctldServiceList list;
    list.found (daemon ("Dummy", {{"auth", "password"}}));
    QVERIFY (list.entries ().first ().toolTip.contains ("cannot send a rigctld password"));
  }

  Q_SLOT void sortedWithoutRegardToCase ()
  {
    RigctldServiceList list;
    list.found (daemon ("beta"));
    list.found (daemon ("alpha"));
    list.found (daemon ("Alpha"));
    QCOMPARE (list.entries ().size (), 3);
    QCOMPARE (list.entries ().at (0).text, QString {"Alpha"});
    QCOMPARE (list.entries ().at (1).text, QString {"alpha"});
    QCOMPARE (list.entries ().at (2).text, QString {"beta"});
  }

  Q_SLOT void foundAgainReplacesTheEntry ()
  {
    RigctldServiceList list;
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    list.found (record ("Dummy", "shack.local.", 4532));
    list.found (record ("Dummy", "shack.local.", 4533));
    QCOMPARE (list.entries ().size (), 1);
    QVERIFY (list.entries ().first ().endpoint.endsWith (":4533"));
    QCOMPARE (changed.count (), 2);
  }

  Q_SLOT void noSignalWithoutChange ()
  {
    RigctldServiceList list;
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    auto const first = daemon ("Dummy", {}, 1);
    list.found (first);
    list.found (first);
    list.found (daemon ("Dummy", {}, 2));
    list.lost (first.id (), 1);
    list.lost ("unknown", 1);
    QCOMPARE (changed.count (), 1);
    list.lost (first.id (), 2);
    QCOMPARE (changed.count (), 2);
  }

  Q_SLOT void badRecordsAreDropped_data ()
  {
    QTest::addColumn<QByteArray> ("instance");
    QTest::addColumn<QByteArray> ("host");
    QTest::addColumn<int> ("port");
    QTest::addColumn<Txt> ("txt");

    QByteArray const name {"Dummy"};
    QByteArray const host {"shack.local."};

    QTest::newRow ("empty instance") << QByteArray {} << host << 4532 << Txt {};
    QTest::newRow ("long instance") << QByteArray (256, 'n') << host << 4532 << Txt {};
    QTest::newRow ("instance not UTF-8") << QByteArray {"\xff\xfe"} << host << 4532 << Txt {};
    QTest::newRow ("instance cut short") << QByteArray {"x\xc3"} << host << 4532 << Txt {};
    QTest::newRow ("empty host") << name << QByteArray {} << 4532 << Txt {};
    QTest::newRow ("host is a dot") << name << QByteArray {"."} << 4532 << Txt {};
    QTest::newRow ("long host") << name << QByteArray (256, 'h') << 4532 << Txt {};
    QTest::newRow ("port 0") << name << host << 0 << Txt {};
    QTest::newRow ("long TXT") << name << host << 4532 << txtOfSize (1301);
    QTest::newRow ("rig not UTF-8") << name << host << 4532 << Txt {{"rig", "\xff"}};
    QTest::newRow ("streams not UTF-8") << name << host << 4532 << Txt {{"streams", "\xff"}};
    QTest::newRow ("auth not UTF-8") << name << host << 4532 << Txt {{"auth", "\xff"}};
    QTest::newRow ("newline in the name") << QByteArray {"Dum\nmy"} << host << 4532 << Txt {};
    QTest::newRow ("tab in the name") << QByteArray {"Dum\tmy"} << host << 4532 << Txt {};
    QTest::newRow ("DEL in the name") << QByteArray {"Dum\x7fmy"} << host << 4532 << Txt {};
    QTest::newRow ("C1 control in the name") << QByteArray {"Dum\xc2\x85my"} << host << 4532 << Txt {};
    QTest::newRow ("line separator in the name") << QByteArray {"Dum\xe2\x80\xa8my"} << host << 4532 << Txt {};
    QTest::newRow ("direction mark in the name") << QByteArray {"Dum\xe2\x80\x8fmy"} << host << 4532 << Txt {};
    QTest::newRow ("direction override in the name") << QByteArray {"Dum\xe2\x80\xaemy"} << host << 4532 << Txt {};
    QTest::newRow ("direction isolate in the name") << QByteArray {"Dum\xe2\x81\xa6my"} << host << 4532 << Txt {};
    QTest::newRow ("name of spaces") << QByteArray {"   "} << host << 4532 << Txt {};
    QTest::newRow ("direction override in rig") << name << host << 4532 << Txt {{"rig", "x\xe2\x80\xaey"}};
    QTest::newRow ("NUL in streams") << name << host << 4532
                                     << Txt {{"streams", QByteArray ("IQ_RX\0x", 7)}};
  }

  Q_SLOT void badRecordsAreDropped ()
  {
    QFETCH (QByteArray, instance);
    QFETCH (QByteArray, host);
    QFETCH (int, port);
    QFETCH (Txt, txt);

    RigctldServiceList list;
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    list.found (record (instance, host, static_cast<quint16> (port), txt));
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 0);
  }

  Q_SLOT void longestAllowedValuesAreListed ()
  {
    RigctldServiceList list;
    list.found (record (QByteArray (255, 'n'), QByteArray (255, 'h') + '.', 65535, txtOfSize (1300)));
    QCOMPARE (list.entries ().size (), 1);
  }

  Q_SLOT void nameWithOtherLettersIsListed ()
  {
    RigctldServiceList list;
    auto const name = QStringLiteral ("K\u00fcche \u7121\u7dda \u0631\u0627\u062f\u064a\u0648 \U0001F4FB");
    list.found (daemon (name.toUtf8 ()));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().text, name);
  }

  Q_SLOT void badRecordLeavesTheEntryAsItIs ()
  {
    RigctldServiceList list;
    auto const good = daemon ("Dummy", {}, 1);
    list.found (good);
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    list.found (record ("Dummy", "shack.local.", 0, {}, 2));
    QCOMPARE (changed.count (), 0);
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});
    // the dropped record did not count its interface
    list.lost (good.id (), 1);
    QVERIFY (list.entries ().isEmpty ());
  }

  Q_SLOT void hostWithOtherCharactersIsDropped_data ()
  {
    QTest::addColumn<QByteArray> ("host");

    QTest::newRow ("space") << QByteArray {"a b.local."};
    QTest::newRow ("colon") << QByteArray {"a:1.local."};
    QTest::newRow ("at") << QByteArray {"u@h.local."};
    QTest::newRow ("bracket") << QByteArray {"[::1]"};
    QTest::newRow ("slash") << QByteArray {"a/b.local."};
    QTest::newRow ("not ASCII") << QByteArray {"caf\xc3\xa9.local."};
    QTest::newRow ("dot") << QByteArray {"."};
    QTest::newRow ("two dots") << QByteArray {".."};
    QTest::newRow ("hyphen") << QByteArray {"-"};
    QTest::newRow ("hyphen first") << QByteArray {"-a.local."};
  }

  Q_SLOT void hostWithOtherCharactersIsDropped ()
  {
    QFETCH (QByteArray, host);

    RigctldServiceList list;
    list.found (record ("Dummy", host, 4532));
    QVERIFY (list.entries ().isEmpty ());
  }

  Q_SLOT void unknownKeysAndTxtversAreIgnored ()
  {
    RigctldServiceList list;
    list.found (daemon ("newer", {{"txtvers", "9"}, {"foo", "bar"}, {"streams", "IQ_RX"}}));
    list.found (daemon ("plain", {{"streams", "IQ_RX"}}));
    QCOMPARE (list.entries ().size (), 2);
    QCOMPARE (list.entries ().at (0).text, QStringLiteral ("newer \u2014 I/Q"));
    QCOMPARE (list.entries ().at (1).text, QStringLiteral ("plain \u2014 I/Q"));
  }

  Q_SLOT void listIsCappedAt64 ()
  {
    RigctldServiceList list;
    for (int i {0}; i < 70; ++i)
      {
        list.found (daemon ("daemon " + QByteArray::number (100 + i)));
      }
    QCOMPARE (list.entries ().size (), 64);

    // losing an ignored one does nothing
    list.lost (daemon ("daemon 169").id (), 1);
    QCOMPARE (list.entries ().size (), 64);

    // a known one is still updated
    list.found (record ("daemon 100", "shack.local.", 4533));
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4533"});

    list.lost (daemon ("daemon 100").id (), 1);
    QCOMPARE (list.entries ().size (), 63);
    list.found (daemon ("late"));
    QCOMPARE (list.entries ().size (), 64);
    QCOMPARE (list.entries ().last ().text, QString {"late"});
  }

  Q_SLOT void clearForgetsEverything ()
  {
    RigctldServiceList list;
    auto const first = daemon ("Dummy", {}, 1);
    list.found (first);
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    list.clear ();
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 1);
    list.lost (first.id (), 1);
    list.clear ();
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 1);
  }

  Q_SLOT void pickWritesTheAddress ()
  {
    RigctldServiceList list;
    list.found (withAddress (daemon ("Dummy"), "192.0.2.7"));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().text, QString {"Dummy"});
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.7:4532"});

    // the same record without an address
    list.found (daemon ("Dummy"));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});

    RigctldServiceList other;
    other.found (daemon ("Dummy"));
    QCOMPARE (other.entries ().size (), 1);
    QCOMPARE (other.entries ().first ().endpoint, QString {"shack.local:4532"});
  }

  Q_SLOT void usableAddressIsWritten_data ()
  {
    QTest::addColumn<QByteArray> ("address");

    QTest::newRow ("private") << QByteArray {"10.0.0.0"};
    QTest::newRow ("this machine") << QByteArray {"127.0.0.1"};
    QTest::newRow ("the only one is link-local") << QByteArray {"169.254.10.1"};
    QTest::newRow ("smallest") << QByteArray {"0.0.0.1"};
    QTest::newRow ("largest") << QByteArray {"255.255.255.255"};
  }

  Q_SLOT void usableAddressIsWritten ()
  {
    QFETCH (QByteArray, address);

    RigctldServiceList list;
    list.found (withAddress (daemon ("Dummy"), address));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString::fromLatin1 (address) + ":4532");
  }

  Q_SLOT void unusableAddressFallsBackToTheName_data ()
  {
    QTest::addColumn<QByteArray> ("address");

    QTest::newRow ("three numbers") << QByteArray {"192.0.2"};
    QTest::newRow ("number above 255") << QByteArray {"192.0.2.256"};
    QTest::newRow ("five numbers") << QByteArray {"192.0.2.7.1"};
    QTest::newRow ("space first") << QByteArray {" 192.0.2.7"};
    QTest::newRow ("space last") << QByteArray {"192.0.2.7 "};
    QTest::newRow ("sign") << QByteArray {"+192.0.2.7"};
    QTest::newRow ("all zero") << QByteArray {"0.0.0.0"};
    QTest::newRow ("IPv6") << QByteArray {"2001:db8::1"};
    QTest::newRow ("letter after a number") << QByteArray {"192.0.2.07x"};
    QTest::newRow ("markup") << QByteArray {"<b>"};
    QTest::newRow ("long text") << QByteArray (300, '1');
    // a zero in front is refused: some programs read such a number as octal
    QTest::newRow ("zeros in front") << QByteArray {"192.0.2.007"};
    QTest::newRow ("one zero in front") << QByteArray {"192.0.02.7"};
    QTest::newRow ("all zero, written long") << QByteArray {"00.0.0.0"};
    QTest::newRow ("four digits") << QByteArray {"192.0.2.0007"};
    QTest::newRow ("empty number") << QByteArray {"192..2.7"};
    QTest::newRow ("dot first") << QByteArray {".192.0.2.7"};
    QTest::newRow ("dot last") << QByteArray {"192.0.2.7."};
    QTest::newRow ("dots only") << QByteArray {"..."};
    QTest::newRow ("minus") << QByteArray {"192.0.2.-7"};
    QTest::newRow ("hexadecimal") << QByteArray {"192.0.2.0x7"};
    QTest::newRow ("newline last") << QByteArray {"192.0.2.7\n"};
    QTest::newRow ("NUL inside") << QByteArray ("192.0.2.7\0" "1", 11);
    QTest::newRow ("port") << QByteArray {"192.0.2.7:1"};
    QTest::newRow ("not ASCII digits") << QByteArray {"192.0.2.\xd9\xa7"};
    QTest::newRow ("a name") << QByteArray {"evil.local"};
  }

  Q_SLOT void unusableAddressFallsBackToTheName ()
  {
    QFETCH (QByteArray, address);

    RigctldServiceList list;
    list.found (withAddress (daemon ("Dummy"), address));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});
    QCOMPARE (list.entries ().first ().toolTip, QString {"<qt>Server: shack.local:4532</qt>"});
  }

  Q_SLOT void addressOfTheLowestInterfaceThatIsNotLinkLocal ()
  {
    RigctldServiceList list;
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    auto const id = daemon ("Dummy").id ();
    list.found (withAddress (daemon ("Dummy", {}, 5), "169.254.10.1"));
    QCOMPARE (list.entries ().first ().endpoint, QString {"169.254.10.1:4532"});
    QCOMPARE (changed.count (), 1);
    list.found (withAddress (daemon ("Dummy", {}, 8), "192.0.2.8"));
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.8:4532"});
    QCOMPARE (changed.count (), 2);
    list.found (withAddress (daemon ("Dummy", {}, 12), "192.0.2.12"));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.8:4532"});
    QCOMPARE (changed.count (), 2);

    list.lost (id, 8);
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.12:4532"});
    QCOMPARE (changed.count (), 3);

    list.lost (id, 12);
    QCOMPARE (list.entries ().first ().endpoint, QString {"169.254.10.1:4532"});
    QCOMPARE (changed.count (), 4);

    list.found (daemon ("Dummy", {}, 3));
    QCOMPARE (list.entries ().first ().endpoint, QString {"169.254.10.1:4532"});
    QCOMPARE (changed.count (), 4);

    // the last address goes, the daemon stays
    list.lost (id, 5);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});
    QCOMPARE (changed.count (), 5);
    list.lost (id, 3);
    QVERIFY (list.entries ().isEmpty ());
    QCOMPARE (changed.count (), 6);
  }

  Q_SLOT void addressDoesNotDependOnTheOrderOfTheReports ()
  {
    RigctldServiceList list;
    list.found (withAddress (daemon ("Dummy", {}, 12), "192.0.2.12"));
    list.found (daemon ("Dummy", {}, 3));
    list.found (withAddress (daemon ("Dummy", {}, 8), "192.0.2.8"));
    list.found (withAddress (daemon ("Dummy", {}, 5), "169.254.10.1"));
    list.found (withAddress (daemon ("Dummy", {}, 4), "0.0.0.0"));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.8:4532"});
  }

  Q_SLOT void addressArrivesLater ()
  {
    RigctldServiceList list;
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};
    list.found (daemon ("Dummy"));
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});
    QCOMPARE (changed.count (), 1);

    list.found (withAddress (daemon ("Dummy"), "192.0.2.7"));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.7:4532"});
    QCOMPARE (changed.count (), 2);

    list.found (withAddress (daemon ("Dummy"), "192.0.2.7"));
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.7:4532"});
    QCOMPARE (changed.count (), 2);
  }

  // The port and the rest are those of the last report, whichever interface
  // the address comes from.
  Q_SLOT void addressOfOneInterfaceWithThePortOfTheLastReport ()
  {
    RigctldServiceList list;
    list.found (withAddress (record ("Dummy", "shack.local.", 4532, {}, 1), "192.0.2.7"));
    list.found (record ("Dummy", "shack.local.", 4533, {}, 2));
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().endpoint, QString {"192.0.2.7:4533"});
  }

  Q_SLOT void toolTipShowsHostAndAddress ()
  {
    RigctldServiceList list;
    list.found (withAddress (daemon ("Dummy", {{"rig", "Dummy rig"}, {"streams", "IQ_RX"}}), "192.0.2.7"));
    QCOMPARE (list.entries ().first ().toolTip, QString {"<qt>Radio: Dummy rig<br>"
                                                         "Server: shack.local:4532<br>"
                                                         "Address: 192.0.2.7<br>"
                                                         "Streams: IQ_RX</qt>"});

    list.found (daemon ("Dummy", {{"rig", "Dummy rig"}, {"streams", "IQ_RX"}}));
    QCOMPARE (list.entries ().first ().toolTip, QString {"<qt>Radio: Dummy rig<br>"
                                                         "Server: shack.local:4532<br>"
                                                         "Streams: IQ_RX</qt>"});

    list.found (withAddress (daemon ("Dummy"), "192.0.2.7"));
    QCOMPARE (list.entries ().first ().toolTip, QString {"<qt>Server: shack.local:4532<br>"
                                                         "Address: 192.0.2.7</qt>"});
  }

  // An address is no reason to list a record, and none to drop it.
  Q_SLOT void addressDoesNotChangeWhatIsDropped ()
  {
    RigctldServiceList list;
    list.found (withAddress (record ("Dummy", "a b.local.", 4532), "192.0.2.7"));
    list.found (withAddress (record ("Dummy", "shack.local.", 0), "192.0.2.7"));
    QVERIFY (list.entries ().isEmpty ());
  }

  Q_SLOT void recordOfAnotherTypeIsNotListed_data ()
  {
    QTest::addColumn<QByteArray> ("type");

    QTest::newRow ("another service") << QByteArray {"_tci._tcp"};
    QTest::newRow ("another protocol") << QByteArray {"_rigctld._udp"};
    QTest::newRow ("only a dot") << QByteArray {"."};
  }

  Q_SLOT void recordOfAnotherTypeIsNotListed ()
  {
    QFETCH (QByteArray, type);

    RigctldServiceList list;
    auto const own = daemon ("Dummy");
    list.found (own);
    QSignalSpy changed {&list, &RigctldServiceList::entriesChanged};

    auto other = record ("Dummy", "other.local.", 4533);
    other.type = type;
    list.found (other);
    QCOMPARE (list.entries ().size (), 1);
    list.lost (other.id (), 1);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().id, own.id ());
    QCOMPARE (list.entries ().first ().endpoint, QString {"shack.local:4532"});
    QCOMPARE (changed.count (), 0);
  }

  Q_SLOT void ownTypeIsListedHoweverItIsWritten_data ()
  {
    QTest::addColumn<QByteArray> ("type");

    QTest::newRow ("as it is asked for") << QByteArray {"_rigctld._tcp"};
    QTest::newRow ("final dot") << QByteArray {"_rigctld._tcp."};
    QTest::newRow ("capital letters and final dot") << QByteArray {"_RIGCTLD._TCP."};
    QTest::newRow ("no type") << QByteArray {};
  }

  Q_SLOT void ownTypeIsListedHoweverItIsWritten ()
  {
    QFETCH (QByteArray, type);

    RigctldServiceList list;
    auto written = daemon ("Dummy");
    written.type = type;
    list.found (written);
    QCOMPARE (list.entries ().size (), 1);
    QCOMPARE (list.entries ().first ().id, written.id ());
    list.lost (written.id (), 1);
    QVERIFY (list.entries ().isEmpty ());
  }

  Q_SLOT void setBrowserConnectsTheFake ()
  {
    FakeServiceBrowser browser;
    RigctldServiceList list;
    list.setBrowser (&browser);
    auto const first = daemon ("Dummy");
    browser.announce (first);
    QCOMPARE (list.entries ().size (), 1);
    browser.withdraw (first.id (), 1);
    QVERIFY (list.entries ().isEmpty ());

    list.setBrowser (nullptr);
    browser.announce (first);
    QVERIFY (list.entries ().isEmpty ());
  }
};

QTEST_GUILESS_MAIN (TestRigctldServiceList)
#include "test_rigctld_service_list.moc"
