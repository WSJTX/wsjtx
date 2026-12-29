#include <QtTest>

#include <QApplication>
#include <QComboBox>
#include <QScrollBar>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>

#include "Audio/IqHuntScheduler.hpp"
#include "widgets/IqHuntPanel.hpp"

namespace
{
  using Result = IqHuntScheduler::Result;
  using Mode = IqHuntRun::Mode;

  Result result (Mode mode, int n)
  {
    Result x;
    x.mode = mode;
    x.what.mode = mode;
    x.utc = QStringLiteral ("%1").arg (n % 10000, 4, 10, QLatin1Char {'0'});
    x.snr = -10;
    x.frequency_hz = 14.08e6 + n;
    x.message = QStringLiteral ("CQ K1ABC %1").arg (n);
    return x;
  }
}

// The lists of results: the newest row is on top and the oldest are dropped from the bottom at a
// row limit. A row the user has clicked or copied is the current row of its list; once it has
// moved down to the limit and is dropped, the list must not jump to the bottom.
class IqHuntPanelListTest : public QObject
{
  Q_OBJECT

private:
  // The main window clamps a submode to these limits, and jt9 rejects 15E: a slot must not offer more.
  Q_SLOT void q65_submodes_follow_the_period ()
  {
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("panel.ini"), QSettings::IniFormat};
    settings.setValue ("IqHunt/Slot0/Mode", 4);        // Q65
    settings.setValue ("IqHunt/Slot0/Submode", 4);     // E, saved with a period that has no E
    settings.setValue ("IqHunt/Slot0/Period", 0);      // 15 s
    settings.setValue ("IqHunt/Slot1/Mode", 4);
    settings.setValue ("IqHunt/Slot1/Submode", 5);     // F
    settings.setValue ("IqHunt/Slot1/Period", 3);      // 120 s
    IqHuntPanel panel {&settings};
    QCOMPARE (panel.slot (0).what.submode, 'C');
    QCOMPARE (panel.slot (1).what.submode, 'F');

    QList<QComboBox *> periods;
    for (auto * box : panel.findChildren<QComboBox *> ()) if (box->findData (300) >= 0) periods << box;
    QCOMPARE (periods.size (), 3);
    for (auto const& row : {qMakePair (300, 'E'), qMakePair (30, 'D'), qMakePair (120, 'D')})
      {
        periods[1]->setCurrentIndex (periods[1]->findData (row.first));
        QCOMPARE (panel.slot (1).what.period_s, row.first);
        QCOMPARE (panel.slot (1).what.submode, row.second);     // kept while the period has it
      }
  }

  void fill (IqHuntPanel & panel, Mode mode, int first, int count)
  {
    for (int i = 0; i < count; ++i) panel.addResults ({result (mode, first + i)});
  }

  // the list that took the rows of a result in this mode
  QTableWidget * list_of (IqHuntPanel & panel, Mode mode)
  {
    panel.addResults ({result (mode, 0)});
    for (auto * t : panel.findChildren<QTableWidget *> ())
      if (t->rowCount () == 1) return t;
    return nullptr;
  }

  void check_stays_at_top (Mode mode, bool selected)
  {
    IqHuntPanel panel {nullptr};
    panel.resize (700, 520);
    panel.show ();
    QApplication::processEvents ();
    auto * const list = list_of (panel, mode);
    QVERIFY (list);
    list->show ();     // the WSPR list is hidden until a slot is set to WSPR
    fill (panel, mode, 1, 520);
    QApplication::processEvents ();
    QVERIFY (list->rowCount () > 400);
    auto * const bar = list->verticalScrollBar ();
    QVERIFY (bar->maximum () > 0);
    bar->setValue (0);
    if (selected)
      {
        list->selectRow (3);
        list->setCurrentCell (3, 0);
      }
    // enough results for that row to reach the limit and be dropped, and then some
    for (int i = 0; i < 700; ++i)
      {
        panel.addResults ({result (mode, 1000 + i)});
        QApplication::processEvents ();
        QCOMPARE (bar->value (), 0);
      }
  }

private Q_SLOTS:
  void clickedRowDroppedAtTheLimitDoesNotScrollToTheBottom () {check_stays_at_top (Mode::FT4, true);}
  void listWithNoClickedRowStaysAtTheTop () {check_stays_at_top (Mode::FT4, false);}
  void wsprListDoesTheSame () {check_stays_at_top (Mode::WSPR, true);}

  void listIsTrimmedToTheLimitAndKeepsTheNewestRow ()
  {
    IqHuntPanel panel {nullptr};
    auto * const list = list_of (panel, Mode::FT4);
    QVERIFY (list);
    fill (panel, Mode::FT4, 1, 900);
    QCOMPARE (list->rowCount (), 500);
    QCOMPARE (list->item (0, 5)->text (), QStringLiteral ("CQ K1ABC 900"));
  }

  void scrolledDownListKeepsItsPositionWhenTrimmed ()
  {
    IqHuntPanel panel {nullptr};
    panel.resize (700, 520);
    panel.show ();
    QApplication::processEvents ();
    auto * const list = list_of (panel, Mode::FT4);
    QVERIFY (list);
    fill (panel, Mode::FT4, 1, 520);
    QApplication::processEvents ();
    auto * const bar = list->verticalScrollBar ();
    bar->setValue (bar->maximum () / 2);
    int const position = bar->value ();
    QVERIFY (position > 0);
    panel.addResults ({result (Mode::FT4, 9000)});
    QApplication::processEvents ();
    QCOMPARE (bar->value (), position);
  }
};

QTEST_MAIN (IqHuntPanelListTest)
#include "test_iq_hunt_panel.moc"
