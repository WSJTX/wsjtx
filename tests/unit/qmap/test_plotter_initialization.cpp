#include <memory>
#include <vector>

#include <QtTest>
#include <QApplication>
#include <QImage>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalSpy>

#include "qmap/plotter.h"
#include "qmap/qmap_runtime_config.h"

class TestablePlotter final : public CPlotter
{
public:
  using CPlotter::mousePressEvent;
};

class TestPlotterInitialization final : public QObject
{
  Q_OBJECT

private slots:
  void sizesHiddenPlotter();
  void appliesANewSpanAtOnce();
  void remembersASpanGivenBeforeSizing();
  void resizingKeepsAnIntegerMHzCentre();
  void restoresZoomHistoryWithoutRetuning();
  void restoresZoomTimestamps();
  void wideningTheSpanLeavesNoStaleTraces();
  void scalesAtTheActiveRateWithoutSetFsample();
  void setFsampleRefreshesTheScaling();
  void ignoresOutOfSpanAndControlClicks();
  void paintsLabelsInTwoDSpectrumMode();
};

void TestPlotterInitialization::sizesHiddenPlotter()
{
  // CPlotter embeds a ~12.5 MB m_zwf array as a direct member (qmap/plotter.h),
  // so it must be heap-allocated -- a stack-local instance overflows the
  // default thread stack.
  auto const plotter = std::make_unique<CPlotter> ();

  QVERIFY (!plotter->isVisible ());
  plotter->ensureSized (1000, 280);

  QCOMPARE (plotter->plotWidth (), 1000);
  QVERIFY (plotter->centerFreq () >= 0);
  QVERIFY (plotter->binsPerPixel () > 0);
}

void TestPlotterInitialization::appliesANewSpanAtOnce()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->ensureSized (1000, 280);
  plotter->setFsample (96000);
  double const initialStart = plotter->startFreq ();

  plotter->applySpan (30);
  QCOMPARE (plotter->startFreq (), initialStart);
  int const narrowBins = plotter->binsPerPixel ();
  float const narrowSpan = plotter->m_fSpan;
  plotter->applySpan (60);
  int const wideBins = plotter->binsPerPixel ();
  float const wideSpan = plotter->m_fSpan;

  // Twice the span needs about twice the bins per pixel, and the displayed span follows
  QVERIFY2 (wideBins >= 2 * narrowBins - 1 && wideBins <= 2 * narrowBins + 1,
            "bins per pixel should follow the span");
  QVERIFY (narrowSpan > 27.f && narrowSpan < 31.f);
  QVERIFY (wideSpan > 57.f && wideSpan < 61.f);
  QCOMPARE (plotter->m_nSpan, 60);
}

void TestPlotterInitialization::resizingKeepsAnIntegerMHzCentre()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->ensureSized (1000, 280);
  plotter->setNkhz (0);
  plotter->applySpan (60);
  double const before = plotter->startFreq ();
  QVERIFY (before < 0);
  plotter->ensureSized (1024, 280);
  QVERIFY (plotter->startFreq () != before);
  QCOMPARE (plotter->startFreq (), -0.5 * plotter->m_fSpan);
}

void TestPlotterInitialization::restoresZoomHistoryWithoutRetuning()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->setPalette ("Linrad");
  plotter->setNkhz (125);
  plotter->ensureSized (1000, 280);
  std::vector<float> wide (1000, 1.e3f);
  std::vector<float> strong (qmap_runtime::activeNfft (), 1.e3f);
  std::vector<float> quiet (qmap_runtime::activeNfft (), 1.e-6f);
  auto zoomPixel = [&] (int row) {
    QImage image (plotter->size (), QImage::Format_ARGB32);
    image.fill (Qt::transparent);
    plotter->render (&image);
    int const zoomTop = (image.height () - 60) / 2 + 60;
    return image.pixelColor (500, zoomTop + row);
  };

  plotter->draw (wide.data (), 0, strong.data ());
  auto const signal = zoomPixel (0);
  QVERIFY (signal != QColor (Qt::black));
  plotter->draw (wide.data (), 0, quiet.data ());
  QCOMPARE (zoomPixel (1), signal);
  plotter->ensureSized (1000, 320);
  QCOMPARE (zoomPixel (1), signal);
  QCOMPARE (zoomPixel (0), QColor (Qt::black));

  plotter->set2Dspec (true);
  plotter->draw (wide.data (), 0, strong.data ());
  plotter->draw (wide.data (), 0, quiet.data ());
  plotter->set2Dspec (false);
  QCOMPARE (zoomPixel (1), signal);
  QCOMPARE (zoomPixel (2), QColor (Qt::black));
  QCOMPARE (zoomPixel (3), signal);

  plotter->draw (wide.data (), 0, strong.data ());
  plotter->draw (wide.data (), 0, quiet.data ());
  plotter->applySpan (30);
  QCOMPARE (zoomPixel (1), signal);
  QCOMPARE (zoomPixel (2), QColor (Qt::black));
}

void TestPlotterInitialization::restoresZoomTimestamps()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->setPalette ("Linrad");
  plotter->setNkhz (125);
  plotter->setFQSO (125, true);
  int constexpr width = 600;
  plotter->ensureSized (width, 280);
  plotter->applySpan (90);

  auto renderTimestamps = [&] {
    QImage image (plotter->size (), QImage::Format_ARGB32);
    image.fill (Qt::transparent);
    plotter->render (&image);
    int const zoomTop = (image.height () - 60) / 2 + 60;
    return image.copy (5, zoomTop, 100, 40);
  };

  QScopedValueRollback<int> const diskPlayback {datcom_.ndiskdat, 1};
  QScopedValueRollback<int> const utc {datcom_.nutc};
  int constexpr rowsPerPeriod = 20;
  std::vector<float> wide (width, 1.e-6f);
  std::vector<float> zoom (qmap_runtime::activeNfft (), 1.e-6f);
  for (int time : {1234, 1235})
    {
      datcom_.nutc = time;
      for (int row = 0; row < rowsPerPeriod; ++row)
        {
          wide[0] = row == 0 ? 1.e30f : 1.e-6f;
          plotter->draw (wide.data (), 0, zoom.data ());
          if (row == 12) renderTimestamps ();
        }
    }

  QImage const timestamps = renderTimestamps ();
  QImage blank (100, rowsPerPeriod, timestamps.format ());
  blank.fill (Qt::black);
  QVERIFY (timestamps.copy (0, 0, 100, rowsPerPeriod) != blank);
  QVERIFY (timestamps.copy (0, rowsPerPeriod, 100, rowsPerPeriod) != blank);

  plotter->applySpan (45);
  QCOMPARE (renderTimestamps (), timestamps);
  plotter->set2Dspec (true);
  plotter->set2Dspec (false);
  QCOMPARE (renderTimestamps (), timestamps);
  plotter->ensureSized (width, 320);
  QCOMPARE (renderTimestamps (), timestamps);
}

void TestPlotterInitialization::remembersASpanGivenBeforeSizing()
{
  // WideGraph's constructor sets the span box (and so the span) before the plot has a size
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->applySpan (45);
  QCOMPARE (plotter->m_nSpan, 45);
  plotter->ensureSized (1000, 280);
  QCOMPARE (plotter->plotWidth (), 1000);
  QVERIFY (plotter->m_fSpan > 42.f && plotter->m_fSpan < 46.f);
}

void TestPlotterInitialization::wideningTheSpanLeavesNoStaleTraces()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->setNkhz (125);
  plotter->setPalette ("Linrad");
  plotter->ensureSized (1000, 280);
  plotter->show ();
  QCoreApplication::processEvents ();
  plotter->applySpan (30);

  // A few rows of strong signal across the whole narrow span
  std::vector<float> s (1000, 1.e3f), splot (qmap_runtime::activeNfft (), 1.e3f);
  for (int row = 0; row < 5; ++row) plotter->draw (s.data (), 0, splot.data ());

  plotter->applySpan (90);                          // three times wider: the old rows cover the middle third
  QCoreApplication::processEvents ();
  QImage image (plotter->size (), QImage::Format_ARGB32);
  image.fill (Qt::transparent);
  plotter->render (&image);

  auto lit = [&] (int x, int y) { return image.pixelColor (x, y).red () + image.pixelColor (x, y).green () > 40; };
  int const y = 30 + 2;                             // third waterfall row (the waterfall starts below the 30 px scale)
  QVERIFY2 (lit (500, y), "the captured middle should show the signal");
  QVERIFY2 (!lit (20, y), "left of the captured range should be empty");
  QVERIFY2 (!lit (980, y), "right of the captured range should be empty");
}

void TestPlotterInitialization::scalesAtTheActiveRateWithoutSetFsample()
{
  // A 256 kHz run sizes the plot before MainWindow hands it the rate; the scaling must already be right
  qmap_runtime::setActive (256000, 131072);
  {
    auto const plotter = std::make_unique<CPlotter> ();
    plotter->applySpan (240);
    plotter->ensureSized (1000, 280);
    // 240 kHz across 1000 pixels at 1.953 Hz per bin is about 123 bins per pixel (328 at 96 kHz scaling)
    QVERIFY2 (plotter->binsPerPixel () >= 122 && plotter->binsPerPixel () <= 124,
              qPrintable (QString::number (plotter->binsPerPixel ())));
  }
  qmap_runtime::setActive (96000, 32768);
}

void TestPlotterInitialization::setFsampleRefreshesTheScaling()
{
  qmap_runtime::setActive (192000, 65536);
  {
    auto const plotter = std::make_unique<CPlotter> ();
    plotter->applySpan (100);
    plotter->ensureSized (1000, 280);
    int const atActive = plotter->binsPerPixel ();
    plotter->setFsample (96000);                    // a later rate change re-derives the scaling
    QVERIFY (plotter->binsPerPixel () > atActive);
  }
  qmap_runtime::setActive (96000, 32768);
}

void TestPlotterInitialization::ignoresOutOfSpanAndControlClicks()
{
  qRegisterMetaType<DecodeClickGesture> ("DecodeClickGesture");
  auto const plotter = std::make_unique<TestablePlotter> ();
  plotter->ensureSized (1000, 280);
  plotter->setFsample (96000);
  plotter->show ();
  QCoreApplication::processEvents ();
  plotter->SetStartFreq (100);
  plotter->m_fSpan = 100.f;

  QMapDecodeLabel label;
  label.callsign = "K1ABC";
  label.receiveFrequencyKHz = 150.;
  label.raw = QByteArray (static_cast<int> (QMapDecodeRowSize), 'x');
  plotter->setDecodeLabels ({label});

  QSignalSpy clicked (plotter.get (), &CPlotter::decodeLabelClicked);
  QVERIFY (clicked.isValid ());
  QImage image (plotter->size (), QImage::Format_ARGB32);
  image.fill (Qt::transparent);
  plotter->render (&image);
  QPoint labelPoint;
  for (int y = 30; y < 60 && labelPoint.isNull (); ++y) {
    for (int x = 0; x < image.width () && labelPoint.isNull (); ++x) {
      auto const color = image.pixelColor (x, y);
      if (color.red () > 200 && color.green () > 200 && color.blue () < 100)
        labelPoint = {x, y};
    }
  }
  QVERIFY (!labelPoint.isNull ());
  QMouseEvent event {QEvent::MouseButtonPress, QPointF (labelPoint),
                     QPointF {plotter->mapToGlobal (labelPoint)},
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier};
  plotter->mousePressEvent (&event);
  QCOMPARE (clicked.size (), 1);

  clicked.clear ();
  label.receiveFrequencyKHz = 1000.;
  plotter->setDecodeLabels ({label});
  QMouseEvent outOfSpanEvent {QEvent::MouseButtonPress, QPointF (999, 35),
                              QPointF {plotter->mapToGlobal (QPoint {999, 35})},
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier};
  plotter->mousePressEvent (&outOfSpanEvent);
  QCOMPARE (clicked.size (), 0);

  label.receiveFrequencyKHz = 150.;
  plotter->setDecodeLabels ({label});
  QMouseEvent controlEvent {QEvent::MouseButtonPress,
                            QPointF (labelPoint.x (), labelPoint.y ()),
                            QPointF {plotter->mapToGlobal (labelPoint)},
                            Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier};
  plotter->mousePressEvent (&controlEvent);
  QCOMPARE (clicked.size (), 0);
}

void TestPlotterInitialization::paintsLabelsInTwoDSpectrumMode()
{
  auto const plotter = std::make_unique<CPlotter> ();
  plotter->ensureSized (1000, 280);
  plotter->setFsample (96000);
  plotter->set2Dspec (true);
  plotter->SetStartFreq (100);

  QMapDecodeLabel label;
  label.callsign = "K1ABC";
  label.receiveFrequencyKHz = plotter->startFreq () + plotter->m_fSpan / 2.;
  plotter->setDecodeLabels ({label});
  plotter->show ();
  QCoreApplication::processEvents ();

  QImage image (plotter->size (), QImage::Format_ARGB32);
  image.fill (Qt::transparent);
  plotter->render (&image);

  int yellowPixels = 0;
  for (int y = 30; y < 60; ++y) {
    for (int x = 470; x < 530; ++x) {
      auto const color = image.pixelColor (x, y);
      if (color.red () > 200 && color.green () > 200 && color.blue () < 100)
        ++yellowPixels;
    }
  }
  QVERIFY (yellowPixels > 0);
}

QTEST_MAIN (TestPlotterInitialization)

#include "test_plotter_initialization.moc"
