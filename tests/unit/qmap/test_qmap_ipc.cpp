#include <QtTest>

#include <array>
#include <cstring>

#include "qmap/qmap_ipc.h"
#include "qmap/qmap_transmit_policy.h"

class TestQMapIpc final : public QObject
{
  Q_OBJECT

private slots:
  void leavesIncompleteBatchPending();
  void acknowledgesCompletedBatch_data();
  void acknowledgesCompletedBatch();
  void decoderPublicationPreservesRequests();
  void reportsMappingCapabilities();
  void clearsOnlyMappedProtocolBytes();
  void mutesDuringTransmitUnlessReceivingDuplex_data();
  void mutesDuringTransmitUnlessReceivingDuplex();
  void removesNoLunarDopplerWhenReceivingDuplex();
};

void TestQMapIpc::leavesIncompleteBatchPending()
{
  QMapDecodeBlock shared {};
  shared.ndecodes = 3;

  QVERIFY (!acknowledgeQMapDecodeBatch (shared));
  QCOMPARE (shared.ndecodes, 3);
}

void TestQMapIpc::acknowledgesCompletedBatch_data()
{
  QTest::addColumn<int> ("completion");
  QTest::newRow ("live") << 1;
  QTest::newRow ("disk") << 2;
}

void TestQMapIpc::acknowledgesCompletedBatch()
{
  QFETCH (int, completion);
  QMapDecodeBlock shared {};
  shared.ndecodes = 3;
  shared.nQDecoderDone = completion;

  QVERIFY (acknowledgeQMapDecodeBatch (shared));
  QCOMPARE (shared.ndecodes, 0);
  QCOMPARE (shared.nQDecoderDone, 0);
}

void TestQMapIpc::decoderPublicationPreservesRequests()
{
  QMapSharedMemory shared {};
  shared.decodes.nWDecoderBusy = 1;
  shared.decodes.nWTransmitting = 60;
  shared.decodes.kHzRequested = 144;
  shared.click.action = QMapClickAction::Select;
  std::memset (shared.click.selectedDecode, 'x', sizeof shared.click.selectedDecode);
  QMapDecodeBlock publication {};
  publication.ndecodes = 2;

  publishQMapDecodeBlock (shared, publication);

  QCOMPARE (shared.decodes.ndecodes, 2);
  QCOMPARE (shared.decodes.nWDecoderBusy, 1);
  QCOMPARE (shared.decodes.nWTransmitting, 60);
  QCOMPARE (shared.decodes.kHzRequested, 144);
  QCOMPARE (shared.click.action, QMapClickAction::Select);
  QByteArray const selectedDecode {shared.click.selectedDecode,
                                   static_cast<int> (sizeof shared.click.selectedDecode)};
  QCOMPARE (selectedDecode, QByteArray (static_cast<int> (QMapDecodeRowSize), 'x'));
}

void TestQMapIpc::reportsMappingCapabilities()
{
  QVERIFY (!qmapDecoderRegionAvailable (qmap_decode_ipc::shared_memory_size - 1));
  QVERIFY (qmapDecoderRegionAvailable (qmap_decode_ipc::shared_memory_size));
  QVERIFY (!qmapClickMailboxAvailable (sizeof (QMapSharedMemory) - 1));
  QVERIFY (qmapClickMailboxAvailable (sizeof (QMapSharedMemory)));
  QVERIFY (qmapClickMailboxAvailable (QMapSharedMemorySize));
}

void TestQMapIpc::clearsOnlyMappedProtocolBytes()
{
  std::array<unsigned char, QMapSharedMemorySize + 16> bytes;
  bytes.fill (0xA5);

  clearQMapSharedMemory (bytes.data (), sizeof (QMapSharedMemory));

  for (std::size_t i = 0; i < sizeof (QMapSharedMemory); ++i)
    QCOMPARE (bytes[i], static_cast<unsigned char> (0));
  for (std::size_t i = sizeof (QMapSharedMemory); i < bytes.size (); ++i)
    QCOMPARE (bytes[i], static_cast<unsigned char> (0xA5));
  QCOMPARE (qmapClearLength (0), std::size_t {0});
  QCOMPARE (qmapClearLength (QMapSharedMemorySize + 1), QMapSharedMemorySize);
}

void TestQMapIpc::mutesDuringTransmitUnlessReceivingDuplex_data()
{
  QTest::addColumn<int> ("wsjtxPeriod");
  QTest::addColumn<bool> ("duplex");
  QTest::addColumn<int> ("mutingPeriod");
  QTest::newRow ("receiving") << 0 << false << 0;
  QTest::newRow ("receiving, duplex") << 0 << true << 0;
  QTest::newRow ("30 s transmit") << 30 << false << 30;
  QTest::newRow ("60 s transmit") << 60 << false << 60;
  QTest::newRow ("30 s transmit, duplex") << 30 << true << 0;
  QTest::newRow ("60 s transmit, duplex") << 60 << true << 0;
}

void TestQMapIpc::mutesDuringTransmitUnlessReceivingDuplex()
{
  QFETCH (int, wsjtxPeriod);
  QFETCH (bool, duplex);
  QFETCH (int, mutingPeriod);

  QCOMPARE (qmapMutingPeriod (wsjtxPeriod, duplex), mutingPeriod);
}

void TestQMapIpc::removesNoLunarDopplerWhenReceivingDuplex()
{
  QCOMPARE (qmapSelfDoppler (13700, false), 13700);
  QCOMPARE (qmapSelfDoppler (-13700, false), -13700);
  QCOMPARE (qmapSelfDoppler (13700, true), 0);
  QCOMPARE (qmapSelfDoppler (-13700, true), 0);
}

QTEST_GUILESS_MAIN (TestQMapIpc)

#include "test_qmap_ipc.moc"
