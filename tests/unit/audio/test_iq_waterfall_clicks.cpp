#include <QtTest>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <algorithm>
#include <vector>

#include "Audio/IqSpectrum.hpp"
#include "widgets/IqWaterfall.hpp"

Q_DECLARE_METATYPE (IqWaterfall::Target)

namespace
{
  constexpr double dial_hz = 14074000.0;
}

// What a click in the IQ window may do: a click that retunes the dial waits to see whether it is the
// first half of a double click, and only the axis and the plot are clickable.
class IqWaterfallClicksTest : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir dir_;
  QSettings * settings_ {nullptr};
  IqWaterfall * w_ {nullptr};
  int near_x_ {-1}, far_x_ {-1}, y_ {0};
  bool boxTookFocus_ {false};

  void add_row ()
  {
    IqSpectrumRow row;
    row.centre_hz = dial_hz;
    row.bin_hz = 96000.0 / 4096.0;
    row.db.assign (4096, -100.0f);
    w_->addRow (row, dial_hz);
  }

  // What the window system delivers for a double click: press, release, the double-click event in
  // place of the second press, release. (QTest::mouseDClick sends the double-click event alone.)
  void double_click (QPoint pos)
  {
    QTest::mouseClick (w_, Qt::LeftButton, {}, pos);
    QTest::mouseDClick (w_, Qt::LeftButton, {}, pos);
    QTest::mouseRelease (w_, Qt::LeftButton, {}, pos);
  }

  int x_with_offset (double lo, double hi) const
  {
    for (int x = 0; x < w_->width (); ++x)
      {
        double const off = w_->rfAt (x) - dial_hz;
        if (off >= lo && off <= hi) return x;
      }
    return -1;
  }

private:
  QDoubleSpinBox * centerBox ()
  {
    auto * box = w_->findChild<QDoubleSpinBox *> ();
    return box;
  }

  // Enter in the box asks, and only once, whatever was typed
  QList<double> typeAndPressEnter (QString const& text)
  {
    auto * box = centerBox ();
    QSignalSpy asked {w_, &IqWaterfall::centerRequested};
    box->setFocus ();
    boxTookFocus_ = box->hasFocus ();
    box->selectAll ();
    if (text.isEmpty ()) QTest::keyClick (box, Qt::Key_Delete);
    else QTest::keyClicks (box, text);
    QTest::keyClick (box, Qt::Key_Return);
    static_cast<void> (QTest::qWaitFor ([&] {return asked.count () >= 1;}, 1000));
    QCoreApplication::processEvents ();            // a second request would arrive here
    QList<double> sent;
    for (auto const& a : asked) sent << a.at (0).toDouble ();
    return sent;
  }

  // a box takes the keyboard focus only in the active window
  bool activate ()
  {
    w_->activateWindow ();
    return QTest::qWaitForWindowActive (w_);
  }

private Q_SLOTS:
  void initTestCase ()
  {
    qRegisterMetaType<IqWaterfall::Target> ();
    // shorter than the system's, so that waiting out the interval is quick
    QApplication::setDoubleClickInterval (120);
  }

  void init ()
  {
    delete w_;
    delete settings_;
    settings_ = new QSettings {dir_.filePath ("iq.ini"), QSettings::IniFormat};
    w_ = new IqWaterfall {settings_};
    w_->resize (900, 700);
    w_->show ();
    QVERIFY (QTest::qWaitForWindowExposed (w_));
    add_row ();                          // rows are kept only while the window is visible
    near_x_ = x_with_offset (300.0, 4500.0);
    far_x_ = x_with_offset (-1e9, -20000.0);
    QVERIFY (near_x_ >= 0);
    QVERIFY (far_x_ >= 0);
    y_ = 58 + 18 + 100;                  // inside the plot, below the toolbar and the axis
  }

  void cleanupTestCase ()
  {
    delete w_;
    delete settings_;
  }

  // The boxes and the readout must show every dial from HF to the microwave bands (the band table runs
  // to 250 GHz) in the window's smallest width, and the window only grows as far as the dial needs.
  void aMicrowaveDialAndCentreFitTheToolbar ()
  {
    w_->resize (930, 700);
    // a font large enough that the readout needs more than the 930 px floor with any platform font, so
    // that the minimum width really follows the dial
    QFont big {w_->font ()};
    big.setPointSize (16);
    w_->setFont (big);
    auto const show_dial = [this] (double mhz) {
      IqSpectrumRow row;
      row.centre_hz = mhz * 1e6;
      row.bin_hz = 96000.0 / 4096.0;
      row.db.assign (4096, -100.0f);
      w_->addRow (row, mhz * 1e6);
      QEvent leave {QEvent::Leave};
      QApplication::sendEvent (w_, &leave);                  // the idle readout, not one for the pointer
    };
    auto const readout = [this] () -> QLabel * {
      for (auto * l : w_->findChildren<QLabel *> ())
        if (l->text ().startsWith ("dial ") || l->text ().contains ("(dial")) return l;
      return nullptr;
    };
    auto const fits = [] (QLabel * l) {return l->fontMetrics ().horizontalAdvance (l->text ()) <= l->width ();};
    // QTest::mouseMove moves the real cursor on a desktop platform, and the window sees the move only while
    // nothing else is on top of it there, so the events go straight to the widget
    auto const move_to = [this] (QPoint const& pos) {
      QMouseEvent move {QEvent::MouseMove, QPointF {pos}, QPointF {w_->mapToGlobal (pos)}, Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier};
      QApplication::sendEvent (w_, &move);
    };
    auto const leave = [this] () {
      QEvent event {QEvent::Leave};
      QApplication::sendEvent (w_, &event);
    };
    int min_hf = 0, min_two_digit = 0;
    for (double const mhz : {7.074, 14.074, 144.174, 1296.1, 10368.1, 76000.0, 250000.0})
      {
        show_dial (mhz);
        auto * box = centerBox ();
        QVERIFY2 (std::abs (box->value () - std::round (mhz * 1e4) / 1e4) < 1e-6,
                  qPrintable (QString {"the box shows %1 for %2"}.arg (box->value ()).arg (mhz)));
        auto * edit = box->findChild<QLineEdit *> ();
        QVERIFY (edit);
        // the window may take a moment to widen
        QTRY_VERIFY2 (edit->fontMetrics ().horizontalAdvance (box->text ()) <= edit->width () - 4,
                      qPrintable (QString {"the box text '%1' is cut off"}.arg (box->text ())));
        QLabel * idle = readout ();
        QVERIFY (idle && idle->text ().startsWith ("dial "));
        QTRY_VERIFY2 (fits (idle), qPrintable (QString {"'%1' is cut off: needs %2, has %3"}.arg (idle->text ())
                      .arg (idle->fontMetrics ().horizontalAdvance (idle->text ())).arg (idle->width ())));
        if (mhz == 7.074) min_hf = w_->minimumWidth ();
        if (mhz == 14.074) min_two_digit = w_->minimumWidth ();
        // under the pointer the readout gives the frequency and the offset from the dial: at the left
        // edge of the view the offset is the most negative (about -40 kHz)
        int x = 0;
        for (; x < w_->width (); ++x)
          if (w_->rfAt (x) - mhz * 1e6 <= -35000.0) break;
        move_to (QPoint {x + 1, y_});
        QLabel * hover = readout ();
        QVERIFY2 (hover && hover->text ().contains ("(dial -"),
                  qPrintable (QString {"hover text '%1' at x=%2 of %3, offset %4"}.arg (hover ? hover->text () : "none")
                              .arg (x).arg (w_->width ()).arg (w_->rfAt (x) - mhz * 1e6)));
        QVERIFY2 (fits (hover), qPrintable (QString {"'%1' is cut off: needs %2, has %3"}.arg (hover->text ())
                  .arg (hover->fontMetrics ().horizontalAdvance (hover->text ())).arg (hover->width ())));
        leave ();
      }
    // a dial with one more digit needs a wider readout than 7.074 does, and the window follows
    QVERIFY2 (min_two_digit > min_hf, qPrintable (QString {"minimum width %1 at 14.074 and %2 at 7.074"}
                                                   .arg (min_two_digit).arg (min_hf)));
    // and the minimum falls back when the dial does
    show_dial (7.074);
    QTRY_COMPARE (w_->minimumWidth (), min_hf);
  }

  void aClickInTheDecoderRangeActsAtOnce ()
  {
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {near_x_, y_});
    QCOMPARE (spy.count (), 1);
  }

  void aClickThatMovesTheDialWaitsAndThenActsOnce ()
  {
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {far_x_, y_});
    QCOMPARE (spy.count (), 0);
    QVERIFY (spy.wait (2000));
    QCOMPARE (spy.count (), 1);
    QVERIFY (std::abs (spy.at (0).at (0).toDouble () - w_->rfAt (far_x_)) < 1.0);
  }

  void aFarClickKeepsTheTargetOfTheButtonOrKey ()
  {
    struct Case {Qt::MouseButton button; Qt::KeyboardModifiers modifiers; IqWaterfall::Target target;};
    for (auto const& c : {Case {Qt::LeftButton, {}, IqWaterfall::Target::Rx},
                          Case {Qt::RightButton, {}, IqWaterfall::Target::Tx},
                          Case {Qt::LeftButton, Qt::ShiftModifier, IqWaterfall::Target::Tx},
                          Case {Qt::LeftButton, Qt::ControlModifier, IqWaterfall::Target::Both}})
      {
        QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
        QTest::mouseClick (w_, c.button, c.modifiers, QPoint {far_x_, y_});
        QVERIFY (spy.wait (2000));
        QCOMPARE (spy.count (), 1);
        QCOMPARE (spy.at (0).at (1).value<IqWaterfall::Target> (), c.target);
      }
  }

  // the box shows where the stream is; that is not a request for a center
  void showingTheStreamsCenterDoesNotAskForIt ()
  {
    QSignalSpy asked {w_, &IqWaterfall::centerRequested};
    IqSpectrumRow row;
    row.centre_hz = 7.2e6;
    row.bin_hz = 5.859375;
    row.db.assign (8192, -100.0f);
    w_->addRow (row, 7.2e6);
    QCOMPARE (centerBox ()->value (), 7.2);
    QCoreApplication::processEvents ();
    QCOMPARE (asked.count (), 0);
  }

  void aDoubleClickIsNotAlsoAClickThatMovesTheDial ()
  {
    QSignalSpy clicked {w_, &IqWaterfall::frequencyClicked};
    QSignalSpy again {w_, &IqWaterfall::decodeAgainRequested};
    double_click (QPoint {far_x_, y_});
    QCOMPARE (again.count (), 1);
    // longer than the interval a single click would have waited
    QTest::qWait (250);
    QCOMPARE (clicked.count (), 0);
  }

  void aDoubleClickOnALabelFarFromTheDialDoesNotMoveTheDial ()
  {
    // a label 20 kHz below the dial
    w_->callUpdate ("CQ", "K1ABC", true, -20000.0 + 1500.0, dial_hz - 1500.0, 15.0, "W1AW",
                    "000000  -10  0.1 1500 ~  CQ K1ABC FN42", 50.0);
    w_->grab ();                          // the label boxes are made when it is painted
    QSignalSpy clicked {w_, &IqWaterfall::frequencyClicked};
    QSignalSpy label {w_, &IqWaterfall::callDoubleClicked};
    int const x = x_with_offset (-20500.0, -19500.0);
    QVERIFY (x >= 0);
    for (int y = 58 + 18 + 2; y < w_->height () - 10 && label.isEmpty (); y += 3)
      double_click (QPoint {x, y});
    QVERIFY2 (!label.isEmpty (), "no label was found under the pointer");
    QTest::qWait (250);
    QCOMPARE (clicked.count (), 0);
  }

  void aSingleClickOnALabelFarFromTheDialDoesNotMoveTheDial ()
  {
    w_->callUpdate ("CQ", "K1ABC", true, -20000.0 + 1500.0, dial_hz - 1500.0, 15.0, "W1AW",
                    "000000  -10  0.1 1500 ~  CQ K1ABC FN42", 50.0);
    w_->grab ();
    int const x = x_with_offset (-20500.0, -19500.0);
    QVERIFY (x >= 0);
    int label_y = -1;
    {
      QSignalSpy label {w_, &IqWaterfall::callDoubleClicked};
      for (int y = 58 + 18 + 2; y < w_->height () - 10 && label.isEmpty (); y += 3)
        {
          double_click (QPoint {x, y});
          label_y = y;
        }
      QVERIFY2 (!label.isEmpty (), "no label was found under the pointer");
    }
    QTest::qWait (250);
    QSignalSpy clicked {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {x, label_y});
    QTest::qWait (250);
    QCOMPARE (clicked.count (), 0);
    // the same frequency off the label does retune
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {x, w_->height () - 40});
    QVERIFY (clicked.wait (2000));
    QCOMPARE (clicked.count (), 1);
  }

  void removingACallLabelImmediatelyDisablesItsHitBox ()
  {
    auto const line = QStringLiteral ("000000  -10  0.1 1500 ~  CQ K1ABC FN42");
    w_->callUpdate ("CQ", "K1ABC", true, -20000.0, dial_hz, 15.0, "W1AW", line, 50.0);
    w_->grab ();
    int const x = x_with_offset (-20500.0, -19500.0);
    QVERIFY (x >= 0);
    QSignalSpy label {w_, &IqWaterfall::callDoubleClicked};
    int label_y = -1;
    for (int y = 58 + 18 + 2; y < w_->height () - 10 && label.isEmpty (); y += 3)
      {
        double_click (QPoint {x, y});
        label_y = y;
      }
    QCOMPARE (label.size (), 1);
    QCOMPARE (label.at (0).at (0).toString (), line);

    w_->setUpdatesEnabled (false);
    w_->removeCallLabels ([] (QString const& call, WaterfallCalls::Kind) { return call == QLatin1String ("K1ABC"); });
    QSignalSpy again {w_, &IqWaterfall::decodeAgainRequested};
    double_click (QPoint {x, label_y});
    QCOMPARE (again.size (), 1);
    QCOMPARE (label.size (), 1);
  }

  void aDoubleClickWhoseReleaseNeverArrivesDoesNotEatTheNextClick ()
  {
    // a box opened by the double click takes the release that would end it
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseDClick (w_, Qt::LeftButton, {}, QPoint {near_x_, y_});
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {near_x_, y_});
    QCOMPARE (spy.count (), 1);
  }

  void aPendingClickIsDroppedWhenTheWindowIsHidden ()
  {
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {far_x_, y_});
    w_->hide ();
    QTest::qWait (250);
    QCOMPARE (spy.count (), 0);
  }

  void theHistoryIsKeptWhileHiddenAndReleasedWhenTheRigIsNoLongerRadioIq ()
  {
    auto const empty = [this] {
        for (auto const * label : w_->findChildren<QLabel *> ()) if (label->text () == "no data yet") return true;
        return false;
      };
    QEvent leave {QEvent::Leave};            // the readout shows again whether there are rows
    QCoreApplication::sendEvent (w_, &leave);
    QVERIFY (!empty ());
    w_->hide ();
    w_->show ();
    QCoreApplication::sendEvent (w_, &leave);
    QVERIFY (!empty ());

    w_->setRadioIqActive (false);
    w_->setRadioIqActive (true);
    w_->show ();
    QCoreApplication::sendEvent (w_, &leave);
    QVERIFY (empty ());
  }

  void theWindowIsClosedAndDisabledWhenTheRigIsNoLongerRadioIq ()
  {
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {far_x_, y_});    // a click waiting for its double click
    w_->setRadioIqActive (false);
    QVERIFY (!w_->isVisible ());
    QVERIFY (!w_->isEnabled ());
    QTest::qWait (250);
    QCOMPARE (spy.count (), 0);

    // and it works again when the rig is a radio IQ rig again
    w_->setRadioIqActive (true);
    QVERIFY (w_->isEnabled ());
    w_->show ();
    QVERIFY (QTest::qWaitForWindowExposed (w_));
    add_row ();
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {near_x_, y_});
    QCOMPARE (spy.count (), 1);
  }

  void clicksOnTheToolbarAndTheBottomPanelDoNothing ()
  {
    auto * panel = new QWidget;
    w_->setBottomPanel (panel);
    w_->resize (900, 700);
    w_->grab ();
    QSignalSpy spy {w_, &IqWaterfall::frequencyClicked};
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {far_x_, 20});                     // toolbar
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {far_x_, w_->height () - 3});      // panel, parent receives it
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {near_x_, w_->height () - 3});
    QTest::qWait (250);
    QCOMPARE (spy.count (), 0);
    // and the plot above still works
    QTest::mouseClick (w_, Qt::LeftButton, {}, QPoint {near_x_, y_});
    QCOMPARE (spy.count (), 1);
  }

  void enterInTheCenterBoxAsksOnceWhatEverWasTyped ()
  {
    QVERIFY (centerBox ());
    QVERIFY2 (activate (), "the window did not become active");
    centerBox ()->setValue (7.0578);
    // the box shows where the center is, so typing the number it shows changes nothing in the box
    QCOMPARE (typeAndPressEnter ("7.0578"), (QList<double> {7057800.0}));
    // a different value is read by the box itself: one request, not two
    QCOMPARE (typeAndPressEnter ("7.06"), (QList<double> {7060000.0}));
    // a blank box means follow the dial, not "keep what it showed"
    QCOMPARE (typeAndPressEnter (""), (QList<double> {0.0}));
    QVERIFY (boxTookFocus_);
    QVERIFY (!centerBox ()->hasFocus ());
  }

  void enterOnTheShownCenterHoldsTheTrueCenterNotTheRoundedOne ()
  {
    // a row whose center is 7036408 Hz makes the box show 7.0364; Enter must hold 7036408
    IqSpectrumRow row;
    row.centre_hz = 7036408.0;
    row.bin_hz = 5.859375;
    row.db.assign (8192, -100.0f);
    w_->addRow (row, 7036408.0);
    QCOMPARE (centerBox ()->value (), 7.0364);
    QCOMPARE (typeAndPressEnter ("7.0364"), (QList<double> {7036408.0}));
  }

  void theWheelOverTheCenterBoxDoesNotSetACenter ()
  {
    centerBox ()->setValue (7.0578);
    QSignalSpy asked {w_, &IqWaterfall::centerRequested};
    QWheelEvent wheel {QPointF {5, 5}, QPointF {centerBox ()->mapToGlobal (QPoint {5, 5})}, QPoint {}, QPoint {0, 120},
                       Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false};
    QApplication::sendEvent (centerBox (), &wheel);
    QCoreApplication::processEvents ();
    QCOMPARE (asked.count (), 0);
    QCOMPARE (centerBox ()->value (), 7.0578);
  }
};

QTEST_MAIN (IqWaterfallClicksTest)
#include "test_iq_waterfall_clicks.moc"
