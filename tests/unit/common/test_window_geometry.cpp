#include <QtTest>
#include <QScreen>

#include "widgets/MultiGeometryWidget.hpp"
#include "widgets/WindowGeometryGuard.hpp"

class TestWindowGeometry : public QObject
{
  Q_OBJECT

  struct GeometryWindow : MultiGeometryWidget<2>
  {
    void change_layout (std::size_t) override {}
  };

private slots:
  void reachableFrame_data ()
  {
    QTest::addColumn<QList<QRect>> ("screens");
    QTest::addColumn<QRect> ("saved");
    QTest::addColumn<QRect> ("expected");

    QRect const primary {0, 24, 1200, 736};
    QRect const left {-1280, 0, 1280, 900};
    QRect const above {0, -1000, 1600, 960};
    QList<QRect> const single {primary};
    QList<QRect> const multiple {primary, left, above};
    QTest::newRow ("single-screen") << single << QRect {20, 60, 400, 250} << QRect {20, 60, 400, 250};
    QTest::newRow ("left-of-primary") << multiple << QRect {-900, 200, 600, 400} << QRect {-900, 200, 600, 400};
    QTest::newRow ("above-primary") << multiple << QRect {900, -850, 600, 400} << QRect {900, -850, 600, 400};
    QTest::newRow ("disconnected") << single << QRect {-900, 200, 600, 400} << QRect {0, 200, 600, 400};
    QTest::newRow ("display-gap") << multiple << QRect {1350, 100, 200, 100} << QRect {1000, 100, 200, 100};
    QTest::newRow ("menu-bar-obscures-grab-region")
      << single << QRect {80, 2, 400, 250} << QRect {80, 24, 400, 250};
    QTest::newRow ("partially-clipped-title-still-reachable")
      << single << QRect {-250, 20, 400, 250} << QRect {-250, 20, 400, 250};
    QTest::newRow ("title-visible-body-stranded")
      << single << QRect {80, 730, 400, 250} << QRect {80, 510, 400, 250};
    QTest::newRow ("straddles-screens") << multiple << QRect {-200, 50, 400, 250} << QRect {-200, 50, 400, 250};
    QTest::newRow ("title-and-body-on-different-screens")
      << QList<QRect> {primary, QRect {0, -776, 1200, 800}}
      << QRect {100, 0, 400, 250} << QRect {100, 0, 400, 250};
    QTest::newRow ("largest-overlap") << multiple << QRect {-1150, -40, 1350, 200} << QRect {-1280, 0, 1280, 200};
    QTest::newRow ("oversized-and-stranded") << single << QRect {1400, -600, 1600, 900} << primary;
    QTest::newRow ("oversized-and-reachable") << single << QRect {0, 24, 1600, 900} << QRect {0, 24, 1600, 900};
    QTest::newRow ("no-work-area") << QList<QRect> {QRect {}} << QRect {1400, 0, 400, 250} << QRect {1400, 0, 400, 250};
  }

  void reachableFrame ()
  {
    QFETCH (QList<QRect>, screens);
    QFETCH (QRect, saved);
    QFETCH (QRect, expected);
    QCOMPARE (WindowGeometryGuard::reachableFrame (saved, 24, screens), expected);
  }

  void embeddedWidgetKeepsItsGeometry ()
  {
    auto const * screen = QGuiApplication::primaryScreen ();
    QWidget parent;
    QWidget child {&parent};
    QRect const geometry {screen->availableGeometry ().bottomRight () + QPoint {100, 100}, QSize {120, 100}};
    child.setGeometry (geometry);
    QWidget other;
    QVERIFY (!WindowGeometryGuard::restore (child, other.saveGeometry ()));
    WindowGeometryGuard::ensureReachable (child);
    WindowGeometryGuard::fitOnScreen (child, *screen);
    QCOMPARE (child.geometry (), geometry);
  }

  void windowStateSurvivesTheGuard ()
  {
    auto const * screen = QGuiApplication::primaryScreen ();
    QWidget window;
    window.resize (320, 200);
    window.move (screen->availableGeometry ().bottomRight () + QPoint {100, 100});
    for (auto state : {Qt::WindowMinimized, Qt::WindowMaximized, Qt::WindowFullScreen})
      {
        window.setWindowState (state);
        auto const saved = window.geometry ();
        WindowGeometryGuard::ensureReachable (window);
        WindowGeometryGuard::fitOnScreen (window, *screen);
        QCOMPARE (window.windowState (), Qt::WindowStates {state});
        QCOMPARE (window.geometry (), saved);
      }
  }

  void carriedGeometrySurvivesStartupLayout ()
  {
    GeometryWindow window;
    QWidget source;
    source.resize (300, 200);
    auto const standalone = source.saveGeometry ();
    source.resize (350, 250);
    window.geometries (1, {QByteArray {}, standalone}, source.saveGeometry ());
    window.setMinimumSize (400, 300);
    window.show ();
    QCOMPARE (window.size (), QSize (400, 300));
    QCOMPARE (window.geometries ()[1], standalone);
    window.setMinimumWidth (420);
    QCOMPARE (window.geometries ()[1], standalone);
    window.resize (470, 350);
    window.resize (420, 300);
    QCOMPARE (window.geometries ()[1], window.saveGeometry ());
  }

  void movingBackKeepsViewGeometry ()
  {
    GeometryWindow window;
    window.show ();
    window.select_geometry (1, true);
    auto const start = window.pos ();
    window.move (start + QPoint {20, 10});
    window.move (start);
    QCOMPARE (window.geometries ()[1], window.saveGeometry ());
  }

  void invalidCarriedGeometryFallsBackToView ()
  {
    GeometryWindow window;
    QWidget source;
    source.resize (320, 240);
    auto const normal = source.saveGeometry ();
    source.resize (380, 260);
    window.geometries (1, {normal, source.saveGeometry ()}, QByteArray {"invalid"});
    QCOMPARE (window.size (), source.size ());
    QVERIFY (!window.carriesGeometry ());
    window.geometries (1, {normal, {}}, QByteArray {"invalid"});
    QCOMPARE (window.size (), QSize (320, 240));
    QVERIFY (window.geometries ()[1].isEmpty ());
  }

  void restoresSelectedLayout ()
  {
    auto const workArea = QGuiApplication::primaryScreen ()->availableGeometry ();
    GeometryWindow window;
    QWidget saved;
    saved.setGeometry (QRect {workArea.topLeft () + QPoint {90, 100}, QSize {300, 200}});
    auto const visible = saved.saveGeometry ();
    saved.move (workArea.bottomRight () + QPoint {500, 500});
    window.geometries (0, {saved.saveGeometry (), visible});
    QVERIFY (workArea.contains (window.frameGeometry ()));
    window.select_geometry (1);
    QEvent layoutRequest {QEvent::LayoutRequest};
    QCoreApplication::sendEvent (&window, &layoutRequest);
    QCOMPARE (window.geometry ().topLeft (), workArea.topLeft () + QPoint (90, 100));
    QCOMPARE (window.size (), QSize (300, 200));
  }

  void restoresReachableWindowWithoutMovingIt ()
  {
    auto const available = QGuiApplication::primaryScreen ()->availableGeometry ();
    QWidget saved;
    saved.resize (360, 220);
    saved.move (available.topLeft () + QPoint {-180, 90});
    auto const frame = saved.frameGeometry ();
    QVERIFY (frame.left () < available.left ());
    QWidget restored;
    QVERIFY (WindowGeometryGuard::restore (restored, saved.saveGeometry ()));
    QCOMPARE (restored.frameGeometry (), frame);
  }
};

QTEST_MAIN (TestWindowGeometry)
#include "test_window_geometry.moc"
