// Tests for LiveCQViewWindow: nothing is asked until it is shown, LiveCQ is asked for the
// band in use only, nothing of another band is kept, a changed call or Only my call keeps the
// spots held, Clear empties the list, Most Recent lists a station once, the columns, and On days.
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QToolButton>
#include <QtTest>

#include "widgets/LiveCQViewWindow.hpp"
#include "../common/ToolWindowTestHost.hpp"
#include "widgets/WantedDaysControl.hpp"
#include "livecq_fake_server.hpp"

Q_DECLARE_METATYPE (QList<HeardByReport>)
Q_DECLARE_METATYPE (LiveCQViewWindow::Selection)

namespace
{
  QString band_of (quint64 f)
  {
    return f >= 144000000 && f < 148000000 ? QString {"2m"} : f >= 420000000 && f < 450000000 ? QString {"70cm"} : f > 14000000 && f < 14350000 ? QString {"20m"} : QString {};
  }

  QString one (QString const& sender, QString const& skedfreq, int band)
  {
    static auto const stamp = QDateTime::currentDateTimeUtc ().toString ("yyyy-MM-dd HH:mm:ss");   // one time for every spot
    return QString {"{\"skedfreq\":\"%1\",\"rxfreq\":478,\"dt\":\"2.50\",\"dB\":-13,\"callsign\":\"%2\",\"grid\":\"FN04\","
                    "\"mode\":\"Q65-60B\",\"utcdatetime\":\"%3\",\"spotter\":\"W9IP\",\"spottergrid\":\"FN12XX\",\"band\":%4}"}
      .arg (skedfreq, sender, stamp).arg (band);
  }

  // a spot of the sender, heard by the spotter, so many seconds ago
  QString at (QString const& sender, QString const& spotter, int seconds_ago)
  {
    auto const stamp = QDateTime::currentDateTimeUtc ().addSecs (-seconds_ago).toString ("yyyy-MM-dd HH:mm:ss");
    return QString {"{\"skedfreq\":\"144.120\",\"rxfreq\":478,\"dB\":-13,\"callsign\":\"%1\",\"grid\":\"FN04\","
                    "\"mode\":\"Q65-60B\",\"utcdatetime\":\"%2\",\"spotter\":\"%3\",\"spottergrid\":\"FN12XX\",\"band\":144}"}
      .arg (sender, stamp, spotter);
  }

  // what the server gives for our call alone
  QByteArray own_reply ()
  {
    return ("[" + one ("K1ABC", "144.120", 144) + "]").toLatin1 ();
  }

  // a spot of K1ABC and of VE3WY on 2 m, and one of K1ABC on 70 cm
  QByteArray reply ()
  {
    return ("[" + one ("K1ABC", "144.120", 144) + "," + one ("VE3WY", "144.120", 144) + "," + one ("K1ABC", "432.065", 432) + "]").toLatin1 ();
  }

  using W = LiveCQViewWindow;
  W::Context const context {"K1ABC", "Q65", "2m", 144120000};
}

class TestLiveCQViewWindow : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase ()
  {
    qRegisterMetaType<QList<HeardByReport>> ();
    qRegisterMetaType<QSet<QDate>> ("QSet<QDate>");
    qRegisterMetaType<LiveCQViewWindow::Selection> ("Selection");     // as the signal names it
  }

  void window_geometry ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    ToolWindowTestHost::checkGeometry (settings, "LiveCQView/geometry", [&] (QWidget * parent) {
      return std::make_unique<W> (&settings, QFont {}, [] {return W::Context {};}, band_of, parent);
    }, false, Qt::Window, {"LiveCQView/window/pos", "LiveCQView/userWidth"});
  }

  void wrapped_filters_fit_above_the_table ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("view.ini"), QSettings::IniFormat};
    ToolWindowTestHost host;
    W w {&settings, QFont {}, [] {return W::Context {"", "FT8", "20m", 14074000};}, band_of, &host};
    w.set_only_my_call (false);
    host.activate ();
    auto * row = w.layout ()->itemAt (0)->layout ();
    QVERIFY (row);
    int const width = 300;
    int const inner = width - w.layout ()->contentsMargins ().left () - w.layout ()->contentsMargins ().right ();
    QVERIFY (row->heightForWidth (inner) > row->sizeHint ().height ());
    QCOMPARE (row->minimumHeightForWidth (inner), row->heightForWidth (inner));
    w.resize (width, w.layout ()->minimumHeightForWidth (width));
    auto * table = w.findChild<QTableView *> ();
    QVERIFY (table);
    for (auto name : {"mycall", "wanted", "wantedDaysBox", "wantedDaysButton", "hidemine", "latest"})
      {
        auto * box = w.findChild<QWidget *> (name);
        QVERIFY2 (box && box->isVisible (), name);
        QRect const bounds {box->mapTo (&w, QPoint {}), box->size ()};
        QVERIFY2 (w.rect ().contains (bounds) && bounds.bottom () < table->y (), name);
      }
  }

  void keyboard_navigation ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    ToolWindowTestHost host;
    W w {&settings, QFont {}, [] {return context;}, band_of, &host};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    w.set_wanted_days (true, {});
    host.setAttribute (Qt::WA_DontShowOnScreen);
    host.show ();
    QTRY_COMPARE (w.model ()->rowCount (), 2);
    host.activate ();
    auto * table = w.findChild<QTableView *> ();
    auto * latest = w.findChild<QCheckBox *> ("latest");
    QVERIFY (table && latest);
    QSignalSpy selected {&w, &W::station_clicked};
    latest->setFocus ();
    QTest::keyClick (latest, Qt::Key_Tab);
    QCOMPARE (host.focusWidget (), table);
    QVERIFY (!table->selectionModel ()->hasSelection ());
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 0);
    QTest::keyClick (table, Qt::Key_Space);
    QTest::keyClick (table, Qt::Key_Enter, Qt::KeypadModifier);
    QCOMPARE (selected.count (), 1);
    QCOMPARE (selected.takeFirst ().first ().value<W::Selection> ().call, w.model ()->visible (0).sender);
    table->clearSelection ();
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 0);
    QTest::keyClick (table, Qt::Key_Down);
    QCOMPARE (table->currentIndex ().row (), 1);
    QTest::keyClick (table, Qt::Key_Return, Qt::ShiftModifier);
    QKeyEvent repeat {QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, {}, true};
    QApplication::sendEvent (table, &repeat);
    QCOMPARE (selected.count (), 0);
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 1);
    QCOMPARE (selected.first ().first ().value<W::Selection> ().call, w.model ()->visible (1).sender);

    host.checkTabOrder ({"Only my call", "Only wanted", "On days", "Choose days …", "Hide my call",
                         "Most Recent", "LiveCQ spots", "Clear", "Spots from LiveCQ.", "Spots from LiveCQ."});
    w.set_only_my_call (true);
    host.checkTabOrder ({"Only my call", "Most Recent", "LiveCQ spots", "Clear", "Spots from LiveCQ.", "Spots from LiveCQ."});
    table->setCurrentIndex (w.model ()->index (0, HeardByModel::Sender));
    QVERIFY (table->currentIndex ().isValid ());
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 1);
  }

  void keyboard_selection_follows_the_report_until_it_leaves_the_list ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    w.set_only_my_call (false);
    w.tick ();
    auto * table = w.findChild<QTableView *> ();
    QVERIFY (table);
    auto * model = w.model ();
    model->set_max_shown (3);
    QSignalSpy selected {&w, &W::station_clicked};
    auto const now = QDateTime::currentSecsSinceEpoch ();
    auto const add = [model, now] (QString const& call, int age, QString const& sked) {
      HeardByReport r;
      r.source = HeardByReport::Source::LiveCq;
      r.receiver = "W9IP";
      r.sender = call;
      r.mode = "Q65-60B";
      r.when = now - age;
      r.frequency = 144120478;
      r.sked = sked;
      return model->add_report (r);
    };
    QVERIFY (add ("AA1AAA", 240, "144.120"));
    QVERIFY (add ("BB1BBB", 180, "144.121"));
    model->tick (now);
    table->setCurrentIndex (model->index (0, HeardByModel::Sender));
    model->tick (now + 60);
    QCOMPARE (table->currentIndex (), model->index (0, HeardByModel::Sender));

    // First grow the list, then shift the rows in place at the cap.
    QVERIFY (add ("CC1CCC", 120, "144.122"));
    model->tick (now + 60);
    QCOMPARE (table->currentIndex (), model->index (1, HeardByModel::Sender));
    QVERIFY (add ("DD1DDD", 60, "144.123"));
    model->tick (now + 60);
    QCOMPARE (table->currentIndex (), model->index (2, HeardByModel::Sender));
    QCOMPARE (selected.count (), 0);
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 1);
    QCOMPARE (selected.takeFirst ().first ().value<W::Selection> ().call, QString {"BB1BBB"});

    // A new report of the same station cannot inherit the old selection.
    w.set_latest_only (true);
    QVERIFY (add ("BB1BBB", 0, "144.135"));
    model->tick (now + 60);
    QCOMPARE (model->visible (0).sked, QString {"144.135"});
    QVERIFY (!table->selectionModel ()->hasSelection ());
    QTest::keyClick (table, Qt::Key_Return);
    QCOMPARE (selected.count (), 0);
  }

  // Only what is on the band in use is kept; the list starts again on another band.
  void the_list_is_the_band_in_use_and_starts_again_when_it_changes ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (w.in_use_text (), QString {"Q65 on 2m"});
    QCOMPARE (w.model ()->all_groups (), 2);                       // the 70 cm spot is not kept
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);                         // every station's, on 2 m
    QVERIFY (!w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Origin));
    QVERIFY (w.status_text ().startsWith ("2 spots on 2m"));
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));
    QVERIFY (!livecq.request ().contains ("callsignName"));

    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);                       // started again
    QCOMPARE (w.in_use_text (), QString {"Q65 on 70cm"});
    QTRY_COMPARE (got.count (), 2);                                // asked for the new band at once
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (432065000))));
    QCOMPARE (w.model ()->all_groups (), 1);                       // only the 70 cm spot of the reply
    w.close ();
  }

  void only_my_call_asks_for_our_call_and_hides_only_wanted ()
  {
    LiveCQFakeServer livecq {reply ()};
    livecq.set_call_body (own_reply ());                           // as the server filters by call
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    timing.wanted_recheck_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    bool wanted = true;
    w.set_wanted ([&wanted] (QString const&, QString const&) {return wanted;});
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    auto * mine = w.findChild<QCheckBox *> ("mycall");
    auto * only_wanted = w.findChild<QCheckBox *> ("wanted");
    QVERIFY (mine->isChecked ());                                  // the default
    QVERIFY (only_wanted->isHidden ());
    QTRY_COMPARE (got.count (), 1);
    QVERIFY (livecq.request ().contains ("callsignName=K1ABC"));
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);                         // K1ABC on 2 m
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.status_text ().startsWith ("1 spot of K1ABC on 2m"));

    mine->setChecked (false);                                      // every station: asked again, the list is not emptied
    QCOMPARE (w.model ()->rowCount (), 1);                         // our spot, kept; the others' come with the reply
    QVERIFY (!only_wanted->isHidden ());
    QTRY_COMPARE (got.count (), 2);
    QVERIFY (!livecq.request ().contains ("callsignName"));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    only_wanted->setChecked (true);
    wanted = false;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                               // Only wanted asks for nothing
    QCOMPARE (w.model ()->rowCount (), 0);                         // nothing is wanted
    QCOMPARE (w.model ()->all_groups (), 2);                       // but the spots are still held
    wanted = true;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.model ()->rowCount (), 2);
    QCOMPARE (got.count (), 2);
    mine->setChecked (true);                                       // "only wanted" is hidden again and does nothing
    QCOMPARE (w.model ()->rowCount (), 1);                         // our call's spot, listed at once
    wanted = false;
    QTRY_COMPARE (got.count (), 3);
    w.tick ();
    QVERIFY (only_wanted->isHidden ());
    QCOMPARE (w.model ()->rowCount (), 1);
    w.close ();
  }

  void nothing_is_asked_while_hidden_or_below_50_MHz ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // hidden
    w.show ();
    QVERIFY (w.livecq ()->busy ());
    w.hide ();
    QVERIFY (!w.livecq ()->busy ());
    ctx.band = "20m";
    ctx.dial_hz = 14076000;
    w.show ();
    QVERIFY (!w.livecq ()->busy ());                       // nothing below 50 MHz
    w.close ();
  }

  void the_choices_are_saved_and_the_boxes_fit_at_the_default_size ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    auto const path = dir.filePath ("view.ini");
    LiveCQFakeServer livecq {"[]"};
    {
      QSettings settings {path, QSettings::IniFormat};
      W w {&settings, QFont {}, [] {return context;}, band_of};
      QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
      w.set_only_my_call (false);
      w.set_only_wanted (true);
      w.set_latest_only (true);
      w.set_hide_my_call (true);
      w.show ();
      w.resize (w.sizeHint ());
      w.tick ();
      for (auto * box : w.findChildren<QCheckBox *> ())
        QVERIFY2 (box->width () >= box->sizeHint ().width (), qPrintable (box->text ()));
      auto * days_button = w.findChild<QToolButton *> ("wantedDaysButton");
      QVERIFY (days_button);
      QVERIFY (days_button->width () >= days_button->sizeHint ().width ());
      w.close ();                                          // saves
    }
    QSettings settings {path, QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isChecked ());
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isChecked ());
    QVERIFY (w.findChild<QCheckBox *> ("latest")->isChecked ());
    QVERIFY (w.findChild<QCheckBox *> ("hidemine")->isChecked ());
    // and the list follows it: two spots of one sender are one row
    w.tick ();
    auto const when = QDateTime::currentSecsSinceEpoch ();
    for (auto const age : {100, 200})
      {
        HeardByReport r;
        r.sender = "VE3WY";
        r.receiver = "W9IP";
        r.mode = "Q65-60B";
        r.frequency = 144120478;
        r.when = when - age;
        r.source = HeardByReport::Source::LiveCq;
        r.id = HeardByReport::id_of (r.receiver, r.when, r.frequency, r.sender);
        QVERIFY (w.model ()->add_report (r));
      }
    w.model ()->refresh ();
    QCOMPARE (w.model ()->rowCount (), 1);
  }

  void the_choices_are_on_two_rows ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("rows.ini"), QSettings::IniFormat};
    LiveCQFakeServer livecq {"[]"};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    w.show ();
    w.resize (w.sizeHint ());
    w.tick ();
    auto * mine = w.findChild<QCheckBox *> ("mycall");
    auto * wanted = w.findChild<QCheckBox *> ("wanted");
    auto * hide = w.findChild<QCheckBox *> ("hidemine");
    auto * latest = w.findChild<QCheckBox *> ("latest");
    auto * days = w.findChild<QCheckBox *> ("wantedDaysBox");
    auto * table = w.findChild<QTableView *> ();
    QVERIFY (mine && wanted && hide && latest && days && table);
    auto const top = [&w] (QWidget * c) {return c->mapTo (&w, QPoint {}).y ();};
    auto const right = [&w] (QWidget * c) {return c->mapTo (&w, QPoint {c->width () - 1, 0}).x ();};
    auto const near_top = [&top] (QWidget * a, QWidget * b) {return qAbs (top (a) - top (b)) <= 2;};
    QVERIFY (near_top (wanted, mine));
    QVERIFY (near_top (hide, days));
    QVERIFY (near_top (latest, days));
    QVERIFY (top (days) > top (mine));
    QVERIFY (top (table) > top (days));
    // with the usual fonts the controls reach no further right than the columns do
    auto const columns = table->mapTo (&w, QPoint {}).x () + table->horizontalHeader ()->length ();
    QVERIFY (right (latest) <= columns);
    QVERIFY (right (wanted) <= columns);
    w.close ();
  }

  void the_rows_widen_the_window_when_the_columns_are_narrower_than_they_are ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("narrow.ini"), QSettings::IniFormat};
    LiveCQFakeServer livecq {"[]"};
    QFont small;
    small.setPointSize (4);                                // narrow columns, the boxes keep the application font
    W w {&settings, small, [] {return context;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    w.show ();
    w.resize (w.sizeHint ());
    w.tick ();
    auto * table = w.findChild<QTableView *> ();
    auto * latest = w.findChild<QCheckBox *> ("latest");
    QVERIFY (table && latest);
    // the rows reach past the columns (else this checks nothing)
    auto const columns = table->mapTo (&w, QPoint {}).x () + table->horizontalHeader ()->length ();
    QVERIFY (latest->mapTo (&w, QPoint {latest->width () - 1, 0}).x () > columns);
    for (auto * box : w.findChildren<QCheckBox *> ())
      QVERIFY2 (box->width () >= box->sizeHint ().width (), qPrintable (box->text ()));
    auto * days_button = w.findChild<QToolButton *> ("wantedDaysButton");
    QVERIFY (days_button);
    QVERIFY (days_button->width () >= days_button->sizeHint ().width ());
    w.close ();
  }

  // Every question is asked once, then again every interval, not at every tick; a changed question
  // waits for the minimum gap, and a call change does not.
  void asking_is_paced_by_the_interval_and_the_gap ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_every_ms = 600000;
    timing.livecq_min_gap_ms = 600000;                     // (no clock to wait on: the gap is shortened below)
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // not due
    QCOMPARE (livecq.requests ().size (), 1);

    w.set_only_my_call (false);                            // another question, too soon
    w.set_only_my_call (true);                             // and back to the first, also too soon
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;                          // the gap has passed
    w.set_timing (timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                        // the question changed: asked again once the gap has passed
    QTRY_COMPARE (got.count (), 2);

    timing.livecq_min_gap_ms = 600000;
    w.set_timing (timing);
    ctx.call = "W9XYZ";                                    // a new call is asked at once
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 3);
    QVERIFY (livecq.request ().contains ("callsignName=W9XYZ"));

    ctx.band = "70cm";                                      // a new band waits for the gap
    ctx.dial_hz = 432065000;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 4);
    w.close ();
  }

  void nothing_is_asked_without_a_call_or_a_band ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    ctx.call.clear ();
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.status_text (), QString {"Set your call in Settings"});
    ctx.call = "K1ABC";
    ctx.band.clear ();                                     // 144.12 MHz, but no band of WSJT-X's
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    ctx.band = "2m";
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    w.close ();
  }

  // A moment outside every band keeps the list; another band clears it; nothing is held for none.
  void a_moment_outside_every_band_keeps_the_list ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    w.set_only_my_call (false);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    ctx.band.clear ();
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 2);               // kept
    QCOMPARE (w.model ()->rowCount (), 0);                 // but nothing is "the band in use"
    ctx.band = "2m";
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);                 // listed again
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);               // another band: cleared
    w.close ();
  }

  // Spots are held for an hour (LiveCQ is asked for the last hour).
  void spots_are_held_for_an_hour ()
  {
    LiveCQFakeServer livecq {own_reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    w.model ()->refresh (QDateTime::currentSecsSinceEpoch () + 3700);
    QCOMPARE (w.model ()->all_groups (), 0);
    w.close ();
  }

  // A call that is not a callsign is not sent to LiveCQ.
  void a_call_that_is_not_a_callsign_asks_nothing ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    ctx.call = "K1ABC+";
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (livecq.requests ().size (), 0);
    ctx.call = "K1ABC";
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    w.close ();
  }

  // The saved "Only wanted" is in force once the application has given the window its predicate.
  void a_saved_only_wanted_applies_to_the_predicate_set_afterwards ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("LiveCQView/onlyMyCall", false);
    settings.setValue ("LiveCQView/onlyWanted", true);
    W w {&settings, QFont {}, [] {return context;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_wanted ([] (QString const&, QString const&) {return false;});     // nothing is wanted
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (w.model ()->all_groups (), 2);
    QCOMPARE (w.model ()->rowCount (), 0);
    w.close ();
  }

  void workspace_polls_in_the_background_and_cancels_on_close ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    ToolWindowTestHost host;
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, &host};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.setWorkspaceActive (false);
    host.show ();
    QVERIFY (w.isVisible ());
    QVERIFY (!w.livecq ()->busy ());

    w.setWorkspaceActive (true);
    QVERIFY (w.livecq ()->busy ());
    w.hide ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE_WITH_TIMEOUT (w.model ()->rowCount (), 1, 5000);
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    QTRY_VERIFY_WITH_TIMEOUT (livecq.request ().contains ("bandSum=8") && !w.livecq ()->busy (), 5000);
    w.show ();
    w.setWorkspaceActive (true);
    QVERIFY (!w.livecq ()->busy ());

    w.set_only_my_call (false);
    QVERIFY (w.livecq ()->busy ());
    w.setWorkspaceActive (false);
    QVERIFY (!w.livecq ()->busy ());
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
  }

  // minimizing is not closing: LiveCQ is still asked
  void minimizing_keeps_asking ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    W::Timing timing;
    timing.livecq_every_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy visibility {&w, &W::visibility_changed};
    w.show ();
    QTRY_VERIFY (!w.livecq ()->busy ());
    auto const asked = livecq.requests ().size ();
    w.showMinimized ();                                  // the window system hides it: a spontaneous hide
    QVERIFY (w.isMinimized ());
    QTRY_VERIFY_WITH_TIMEOUT (livecq.requests ().size () > asked, 5000);   // the once-a-second timer still asks
    QCOMPARE (visibility.count (), 1);
    w.close ();
  }

  // With every station's spots listed, the question does not name our call: a changed call keeps
  // the spots and the schedule (a spot that has left the newest 200 would not come back).  Our
  // call's own question starts again.
  void a_changed_call_keeps_the_spots_when_only_my_call_is_off ()
  {
    LiveCQFakeServer livecq {reply ()};
    livecq.set_call_body (own_reply ());
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    auto const asked = livecq.requests ().size ();

    QSignalSpy redrawn {w.model (), &QAbstractItemModel::dataChanged};
    redrawn.clear ();
    ctx.call = "W3SZ";
    w.tick ();
    QVERIFY (redrawn.count () > 0);                                // the rows of our call are drawn apart
    QCOMPARE (w.model ()->rowCount (), 2);                         // kept
    QVERIFY (!w.livecq ()->busy ());                               // nothing dropped, nothing asked again

    // and a call that is not a callsign does not stop a question that does not name it
    ctx.call = "W3SZ+";
    auto every = timing;
    every.livecq_every_ms = 0;
    w.set_timing (every);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.model ()->rowCount (), 2);
    QVERIFY (livecq.requests ().size () > asked);                  // asked: the call plays no part
    ctx.call.clear ();                                             // nor does having none
    auto const before_empty = livecq.requests ().size ();
    w.tick ();
    QTRY_VERIFY (livecq.requests ().size () > before_empty);
    QTRY_VERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.model ()->rowCount (), 2);
    QVERIFY (w.status_text ().startsWith ("2 spots on 2m"));

    // our call's own question: a changed call starts again, and asks at once for the new call
    ctx.call = "K1ABC";
    auto const replies_before = got.count ();
    w.set_only_my_call (true);
    QTRY_VERIFY (got.count () > replies_before);                   // the reply to our call's question
    QTRY_VERIFY (!w.livecq ()->busy ());
    ctx.call = "W3SZ";
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    QVERIFY (livecq.request ().contains ("callsignName=W3SZ"));
    w.close ();
  }

  // Clear empties the list, and LiveCQ's last hour does not bring the same spots back; another band starts afresh.
  void clear_empties_the_list_and_the_same_spots_do_not_come_back ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    timing.livecq_every_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_VERIFY (got.count () >= 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    auto * clear = w.findChild<QPushButton *> ("clear");
    QVERIFY (clear);
    clear->click ();
    QCOMPARE (w.model ()->rowCount (), 0);
    auto const replies = got.count ();
    w.tick ();                                                     // asked again (every_ms 0)
    QTRY_VERIFY (got.count () > replies);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);                         // the same spots stay away
    QVERIFY (w.model ()->cleared ());

    ctx.band = "70cm";                                             // another band, and back: afresh
    ctx.dial_hz = 432065000;
    w.tick ();
    QVERIFY (!w.model ()->cleared ());
    ctx.band = "2m";
    ctx.dial_hz = 144120000;
    w.tick ();
    auto const before = got.count ();
    QTRY_VERIFY (got.count () > before);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    w.close ();
  }

  // Clear applies to every station's held spots: unchecking Only my call after it brings none of
  // them back, and the reply count says that spots up to Clear are not counted.
  void clear_empties_every_stations_held_spots ()
  {
    LiveCQFakeServer livecq {reply ()};
    livecq.set_call_body (own_reply ());
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    timing.livecq_every_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_VERIFY (got.count () >= 1);
    w.set_only_my_call (false);                                    // every station's spots are held too
    QTRY_VERIFY (w.model ()->all_groups () == 2);
    w.set_only_my_call (true);
    QCOMPARE (w.model ()->rowCount (), 1);                         // listed: our call's
    w.findChild<QPushButton *> ("clear")->click ();
    w.set_only_my_call (false);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);                         // VE3WY's held spot did not come back
    auto const replies = got.count ();
    w.tick ();
    QTRY_VERIFY (got.count () > replies);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);                         // nor does the next reply bring it
    auto const reply_text = [&w] {
      for (auto * l : w.findChildren<QLabel *> ())
        if (l->text ().startsWith ("LiveCQ:")) return l->text ();
      return QString {};
    };
    QVERIFY2 (reply_text ().contains ("up to Clear"), qPrintable (reply_text ()));
    w.findChild<QPushButton *> ("clear")->click ();
    QVERIFY (reply_text ().isEmpty ());                            // the count of a list that is gone
    w.close ();
  }

  // The columns: LiveCQ's own sked frequency, audio offset and dT, in the window's order; none of the
  // distance, band, MHz and bearing columns of the other lists.
  void the_columns_are_livecqs_own_values_in_order ()
  {
    LiveCQFakeServer livecq {reply ()};
    livecq.set_call_body (own_reply ());
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    auto * table = w.findChild<QTableView *> ();
    auto const shown = [&w, table] {
      QStringList names;
      auto * header = table->horizontalHeader ();
      for (int v = 0; v < header->count (); ++v)
        {
          auto const logical = header->logicalIndex (v);
          if (!table->isColumnHidden (logical))
            names << w.model ()->headerData (logical, Qt::Horizontal, Qt::DisplayRole).toString ();
        }
      return names;
    };
    // our call: the sender is ours, so its columns are not shown
    QCOMPARE (shown (), (QStringList {"UTC", "Ago", "SkedFreq", "RxFreq", "Mode", "dB", "dT", "Spotter", "Rx Grid"}));
    QCOMPARE (w.model ()->rowCount (), 1);
    QCOMPARE (w.model ()->index (0, HeardByModel::SkedFreq).data ().toString (), QString {"144.120"});
    QCOMPARE (w.model ()->index (0, HeardByModel::RxFreq).data ().toString (), QString {"478"});
    QCOMPARE (w.model ()->index (0, HeardByModel::Dt).data ().toString (), QString {"2.50"});
    w.set_only_my_call (false);
    QCOMPARE (shown (), (QStringList {"UTC", "Ago", "SkedFreq", "RxFreq", "Call", "Grid", "Mode", "dB", "dT", "Spotter", "Rx Grid"}));
    QCOMPARE (w.findChild<QCheckBox *> ("latest")->text (), QString {"Most Recent"});
    w.close ();
  }

  // Most Recent: one row for each transmitting station, whoever heard it; unchecked, every spot again.
  void most_recent_only_lists_one_spot_for_each_station ()
  {
    auto const everyone = ("[" + at ("VE3WY", "W9IP", 300) + "," + at ("VE3WY", "W9IP", 60) + ","
                           + at ("K1ABC", "W9IP", 120) + "]").toLatin1 ();
    auto const ours = ("[" + at ("K1ABC", "W9IP", 200) + "," + at ("K1ABC", "W9IP", 20) + ","
                       + at ("K1ABC", "DK3RW", 100) + "]").toLatin1 ();
    LiveCQFakeServer livecq {everyone};
    livecq.set_call_body (ours);
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    auto * latest = w.findChild<QCheckBox *> ("latest");
    QVERIFY (latest);
    QVERIFY (!latest->isChecked ());                               // off by default
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 3);                         // our call: every spot
    latest->setChecked (true);
    QCOMPARE (w.model ()->rowCount (), 1);                         // our newest, whoever heard it
    QCOMPARE (w.model ()->visible (0).receiver, QString {"W9IP"});
    QVERIFY (w.status_text ().startsWith ("1 spot of K1ABC"));
    latest->setChecked (false);
    QCOMPARE (w.model ()->rowCount (), 3);

    w.set_only_my_call (false);
    QTRY_COMPARE (got.count (), 2);                                // every station's spots are added
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 6);                         // the spots of our call are among them
    latest->setChecked (true);
    QCOMPARE (w.model ()->rowCount (), 2);                         // one for each sender
    QCOMPARE (w.model ()->visible (0).sender, QString {"K1ABC"});  // (its newest, of 20 s)
    QCOMPARE (w.model ()->visible (1).sender, QString {"VE3WY"});  // once, the newest of 60 s
    w.close ();
  }

  // Hide my call: the spots of our own call are left out of every station's list, and the box
  // is there only with Only my call unchecked.
  void hide_my_call_leaves_our_spots_out ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    w.set_only_my_call (false);
    w.tick ();
    auto const when = QDateTime::currentSecsSinceEpoch () - 100;
    auto const add = [&w, when] (QString const& sender) {
      HeardByReport r;
      r.sender = sender;
      r.sender_grid = "FN04";
      r.receiver = "W9IP";
      r.mode = "Q65-60B";
      r.frequency = 144120478;
      r.when = when;
      r.sked = "144.120";
      r.source = HeardByReport::Source::LiveCq;
      r.id = HeardByReport::id_of (r.receiver, r.when, r.frequency, r.sender);
      QVERIFY (w.model ()->add_report (r));
    };
    add ("K1ABC");
    add ("VE3WY");
    w.model ()->refresh ();
    w.show ();
    auto * box = w.findChild<QCheckBox *> ("hidemine");
    QVERIFY (box);
    QVERIFY (!box->isChecked ());                                  // off by default
    QVERIFY (box->isVisible ());
    QCOMPARE (w.model ()->rowCount (), 2);
    box->setChecked (true);
    QCOMPARE (w.model ()->rowCount (), 1);
    QCOMPARE (w.model ()->visible (0).sender, QString {"VE3WY"});
    box->setChecked (false);
    QCOMPARE (w.model ()->rowCount (), 2);
    box->setChecked (true);
    w.set_only_my_call (true);                                     // our own spots: the box does not apply
    QVERIFY (!box->isVisible ());
    QCOMPARE (w.model ()->rowCount (), 1);
    QCOMPARE (w.model ()->visible (0).sender, QString {"K1ABC"});
    w.close ();
  }

  // On days: the box and the days that count as worked for Only wanted.  Set from outside they
  // make no signal, changed here they do, and the calls wanted are judged again either way.
  void on_days_are_set_from_outside_and_changed_here ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    // wanted while no day is chosen and not wanted once days are chosen, which is what a log with
    // QSOs on them would give: it follows the days the window holds when it is asked
    int asked = 0;
    QSet<QDate> seen;
    w.set_wanted ([&] (QString const&, QString const&) {
        ++asked;
        seen = w.wanted_days ();
        return w.wanted_days ().isEmpty ();
      });
    w.set_only_my_call (false);
    w.set_only_wanted (true);
    w.tick ();                                                     // the band in use
    HeardByReport r;
    r.sender = "VE3WY";
    r.receiver = "W9IP";
    r.mode = "Q65-60B";
    r.frequency = 144120478;
    r.when = QDateTime::currentSecsSinceEpoch () - 100;
    r.source = HeardByReport::Source::LiveCq;
    r.id = HeardByReport::id_of (r.receiver, r.when, r.frequency, r.sender);
    QVERIFY (w.model ()->add_report (r));
    w.model ()->refresh ();
    QCOMPARE (w.model ()->rowCount (), 1);
    QVERIFY (w.wanted_days ().isEmpty ());                         // off

    auto * control = w.findChild<WantedDaysControl *> ();
    QVERIFY (control);
    auto * box = control->findChild<QCheckBox *> ("wantedDaysBox");
    auto * button = control->findChild<QToolButton *> ("wantedDaysButton");
    QVERIFY (box && button);
    QVERIFY (!button->isEnabled ());
    QSignalSpy changed {&w, &W::wanted_days_changed};
    QSet<QDate> const days {QDate {2026, 11, 28}, QDate {2026, 11, 29}};
    auto before = asked;
    w.set_wanted_days (true, days);                                // from outside: Active Stations
    QCOMPARE (w.wanted_days (), days);
    QVERIFY (box->isChecked ());
    QCOMPARE (button->text (), QString {"2 days"});
    QVERIFY (button->isEnabled ());
    QCOMPARE (changed.count (), 0);                                // no signal for it
    QVERIFY (asked > before);                                      // judged again, with the new days
    QCOMPARE (seen, days);
    QCOMPARE (w.model ()->rowCount (), 0);                         // and the list and its count follow at once
    QVERIFY (w.status_text ().startsWith ("0 spots"));

    before = asked;
    w.set_wanted_days (true, days);                                // as it is: nothing
    QCOMPARE (asked, before);
    QCOMPARE (changed.count (), 0);

    QSet<QDate> const other {QDate {2026, 11, 30}};
    w.set_wanted_days (true, other);                               // the days alone changed
    QCOMPARE (w.wanted_days (), other);
    QCOMPARE (button->text (), QString {"1 day"});
    QCOMPARE (seen, other);
    QCOMPARE (changed.count (), 0);

    box->setChecked (false);                                       // the user
    QCOMPARE (changed.count (), 1);
    QCOMPARE (changed.at (0).at (0).toBool (), false);
    QCOMPARE (changed.at (0).at (1).value<QSet<QDate>> (), other); // the days are kept
    QVERIFY (w.wanted_days ().isEmpty ());
    QVERIFY (!button->isEnabled ());
    QCOMPARE (w.model ()->rowCount (), 1);
    QVERIFY (w.status_text ().startsWith ("1 spot"));

    box->setChecked (true);
    QCOMPARE (changed.count (), 2);
    button->click ();                                              // the calendar: a day is added
    QFrame * popup = nullptr;
    for (auto * top : QApplication::topLevelWidgets ())
      if (auto * frame = qobject_cast<QFrame *> (top); frame && frame->windowType () == Qt::Popup)
        popup = frame;
    QVERIFY (popup);
    for (auto * cell : popup->findChildren<QToolButton *> ())
      {
        auto const day = cell->property ("day").toDate ();
        if (cell->isEnabled () && day == QDate (2026, 11, 15))    // the month of the newest chosen day is shown
          {
            cell->click ();
            break;
          }
      }
    popup->close ();
    QCOMPARE (changed.count (), 3);
    QCOMPARE (w.wanted_days ().size (), 2);
    QVERIFY (w.wanted_days ().contains (QDate {2026, 11, 30}));

    // shown with Only wanted, that is while Only my call is unchecked
    QVERIFY (!control->isHidden ());
    w.set_only_my_call (true);
    QVERIFY (control->isHidden ());
  }

  // The box and the days are kept in Active Stations' settings group when that window is not open.
  void on_days_load_and_save_as_active_stations_keeps_them ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    QVERIFY (!WantedDaysControl::load (&settings, "ActiveStations").on);
    QVERIFY (WantedDaysControl::load (&settings, "ActiveStations").days.isEmpty ());
    QSet<QDate> const days {QDate {2026, 11, 28}, QDate {2026, 11, 29}};
    WantedDaysControl::save (&settings, "ActiveStations", {true, days});
    auto const loaded = WantedDaysControl::load (&settings, "ActiveStations");
    QVERIFY (loaded.on);
    QCOMPARE (loaded.days, days);
    QCOMPARE (settings.value ("ActiveStations/WantedDayList").toStringList (),
              (QStringList {"2026-11-28", "2026-11-29"}));
    settings.setValue ("ActiveStations/WantedDayList", QStringList {"2026-11-28", "not a day"});
    QCOMPARE (WantedDaysControl::load (&settings, "ActiveStations").days, (QSet<QDate> {QDate {2026, 11, 28}}));
  }

  // What calling a row's station means: the mode and submode, the period, which period is ours (the
  // opposite of the station's) and the sked frequency.
  void the_plan_for_a_station_follows_its_spot ()
  {
    qint64 const even = 1795011000 - 1795011000 % 120;               // a minute that starts a pair of periods
    auto const plan = [] (QString const& mode, QString const& sked, qint64 when, int period = 60) {
      return W::plan ({"VE3WY", "FN04", mode, sked, when}, period, "K1ABC");
    };
    auto p = plan ("Q65-60B", "144.120", even);
    QVERIFY (p);
    QCOMPARE (p->mode, QString {"Q65"});
    QCOMPARE (p->period, 60);
    QCOMPARE (p->submode, 1);
    QVERIFY (!p->tx_first);                                           // it started in the even period: we use the odd
    QCOMPARE (p->sked_hz, quint64 {144120000});
    p = plan ("Q65-60B", "144.120", even + 60);
    QVERIFY (p);
    QVERIFY (p->tx_first);
    for (auto const& letter : {"A", "B", "C", "D", "E"})               // the submodes of Q65-60
      {
        p = plan (QString {"Q65-60"} + letter, "144.120", even);
        QVERIFY (p);
        QCOMPARE (p->submode, QString {letter}.at (0).unicode () - 'A');
      }
    for (auto const& letter : {"A", "B", "C", "D"})                    // and of Q65-30
      {
        p = plan (QString {"Q65-30"} + letter, "144.120", even);
        QVERIFY (p);
        QCOMPARE (p->submode, QString {letter}.at (0).unicode () - 'A');
      }
    QVERIFY (!plan ("Q65-60F", "144.120", even));                     // beyond what the main window allows
    QVERIFY (!plan ("Q65-30E", "144.120", even));
    QVERIFY (!plan ("Q65-30F", "144.120", even));
    QVERIFY (!plan ("Q65E", "144.120", even, 30));                    // no period named: the main window's
    p = plan ("Q65E", "144.120", even, 60);
    QVERIFY (p);
    QCOMPARE (p->period, 60);
    QCOMPARE (p->submode, 4);
    QVERIFY (!p->needs_vhf_features);
    for (auto const second : {1, 30, 59})                             // a spot dated some way into its period
      {
        p = plan ("Q65-60B", "144.120", even + second);
        QVERIFY (p);
        QVERIFY (!p->tx_first);
        p = plan ("Q65-60B", "144.120", even + 60 + second);
        QVERIFY (p);
        QVERIFY (p->tx_first);
      }
    for (auto const second : {1, 15, 29})                             // and of 30 s
      {
        p = plan ("Q65-30B", "144.120", even + second);
        QVERIFY (p);
        QVERIFY (!p->tx_first);
        p = plan ("Q65-30B", "144.120", even + 30 + second);
        QVERIFY (p);
        QVERIFY (p->tx_first);
        p = plan ("Q65-30B", "144.120", even + 60 + second);
        QVERIFY (p);
        QVERIFY (!p->tx_first);
      }
    QVERIFY (!plan ("Q65-60B", "144.120", 0));                        // no time
    QVERIFY (!plan ("Q65-60B", "144.120", -60));
    p = plan ("Q65-30C", "1296.070", even);
    QVERIFY (p);
    QVERIFY (!p->needs_vhf_features);
    QCOMPARE (p->period, 30);
    QCOMPARE (p->submode, 2);
    QVERIFY (!p->tx_first);
    QCOMPARE (p->sked_hz, quint64 {1296070000});
    p = plan ("Q65-30C", "1296.070", even + 60);
    QVERIFY (p);
    QVERIFY (!p->tx_first);
    p = plan ("Q65-30C", "1296.070", even + 30);
    QVERIFY (p);
    QVERIFY (p->tx_first);
    for (auto const& letter : {"A", "B", "C"})                         // every JT65 submode, whatever the main window's period
      {
        p = plan (QString {"JT65"} + letter, "144.120", even + 60, 30);
        QVERIFY (p);
        QCOMPARE (p->mode, QString {"JT65"});
        QCOMPARE (p->period, 60);
        QCOMPARE (p->submode, QString {letter}.at (0).unicode () - 'A');
        QVERIFY (p->tx_first);
        QCOMPARE (p->needs_vhf_features, QString {letter} != "A");      // plain JT65 is JT65A
      }
    p = plan ("JT65", "144.120", even);
    QVERIFY (p);
    QCOMPARE (p->submode, 0);
    QVERIFY (!p->needs_vhf_features);
    p = plan ("Q65A", "144.120", even, 30);                           // no period named: the main window's
    QVERIFY (p);
    QCOMPARE (p->period, 30);
    p = plan ("Q65A", "144.120", even, 15);
    QVERIFY (p);
    QCOMPARE (p->period, 60);
    QVERIFY (!plan ("Q65-60B", "x", even));                           // no frequency to go to
    QVERIFY (!plan ("Q65-60B", "", even));
    QVERIFY (!plan ("Q65-60B", "0", even));
    QVERIFY (!plan ("Q65-60B", "0.01", even));                        // the server's placeholder
    QVERIFY (!plan ("Q65-60B", "0.999", even));
    QVERIFY (!plan ("Q65-60B", "1000000", even));
    p = plan ("Q65-60B", "50.313", even);                             // 6 m, and the bounds of what is usable
    QVERIFY (p);
    QCOMPARE (p->sked_hz, quint64 {50313000});
    QVERIFY (plan ("Q65-60B", "1", even));
    QVERIFY (plan ("Q65-60B", "999999", even));
    QVERIFY (!plan ("Q65-60B", "inf", even));                         // not a frequency
    QVERIFY (!plan ("Q65-60B", "nan", even));
    QVERIFY (!plan ("Q65-60B", "1e300", even));
    QVERIFY (!plan ("FT8", "144.120", even));                         // not a mode to switch to
    QVERIFY (!W::plan ({"", "FN04", "Q65-60B", "144.120", even}, 60, "K1ABC"));         // no station
    QVERIFY (!W::plan ({"k1abc", "FN42", "Q65-60B", "144.120", even}, 60, "K1ABC"));    // our own call
    QVERIFY (W::plan ({"k1abc", "FN42", "Q65-60B", "144.120", even}));                  // (no call of ours given)
  }

  // A left click on a row hands its station on, with Only my call unchecked; with it checked the rows
  // are our own spots and nothing is selected.
  void clicking_a_row_selects_its_station ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of};
    w.set_only_my_call (false);
    w.tick ();                                                     // the band in use
    auto const when = QDateTime::currentSecsSinceEpoch () - 100;
    auto const add = [&w, when] (QString const& sender, QString const& grid) {
      HeardByReport r;
      r.sender = sender;
      r.sender_grid = grid;
      r.receiver = "W9IP";
      r.mode = "Q65-60B";
      r.frequency = 144120478;
      r.when = when;
      r.sked = "144.120";
      r.source = HeardByReport::Source::LiveCq;
      r.id = HeardByReport::id_of (r.receiver, r.when, r.frequency, r.sender);
      QVERIFY (w.model ()->add_report (r));
    };
    add ("VE3WY", "FN04");
    add ("K1ABC", "FN42");
    w.model ()->refresh ();
    QCOMPARE (w.model ()->rowCount (), 2);
    auto * table = w.findChild<QTableView *> ();
    QVERIFY (table);
    QSignalSpy clicked {&w, &W::station_clicked};
    int ve3wy = 0;
    for (int i = 0; i < w.model ()->rowCount (); ++i)
      if (w.model ()->visible (i).sender == "VE3WY") ve3wy = i;
    Q_EMIT table->clicked (w.model ()->index (ve3wy, 0));
    QCOMPARE (clicked.count (), 1);
    auto const selected = clicked.at (0).at (0).value<W::Selection> ();
    QCOMPARE (selected.call, QString {"VE3WY"});
    QCOMPARE (selected.grid, QString {"FN04"});
    QCOMPARE (selected.mode, QString {"Q65-60B"});
    QCOMPARE (selected.sked, QString {"144.120"});
    QCOMPARE (selected.when, when);
    Q_EMIT table->clicked (QModelIndex {});                       // not a row
    QCOMPARE (clicked.count (), 1);

    w.set_only_my_call (true);                                    // our own spots: nothing to call
    w.model ()->refresh ();
    QVERIFY (w.model ()->rowCount () >= 1);
    Q_EMIT table->clicked (w.model ()->index (0, 0));
    QCOMPARE (clicked.count (), 1);
  }

  // With no call, Only my call lists nothing: every station's spots held are not ours.
  void an_empty_call_lists_nothing_when_only_my_call_is_checked ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    ctx.call.clear ();
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);                         // every station's list does not need a call
    w.set_only_my_call (true);
    QCOMPARE (w.model ()->rowCount (), 0);
    w.close ();
  }

  // A changed call with Only my call off does not drop the reply still on its way.
  void a_changed_call_keeps_the_reply_in_flight_when_only_my_call_is_off ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QVERIFY (w.livecq ()->busy ());
    ctx.call = "W3SZ";
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                                // not dropped
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    QCOMPARE (livecq.requests ().size (), 1);
    w.close ();
  }
};

QTEST_MAIN (TestLiveCQViewWindow)
#include "test_livecqview_window.moc"
