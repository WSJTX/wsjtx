#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStackedWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>

#include "ToolWindowTestHost.hpp"
#include "widgets/activeStations.h"
#include "widgets/DaysCalendar.hpp"
#include "widgets/WantedDaysControl.hpp"
#include "widgets/Theme.hpp"
#include "lib/qra/q65/q65_limits.h"

class TestActiveStations : public QObject
{
  Q_OBJECT

private slots:
  void transitions();
  void narrowQ65Filters_data ();
  void narrowQ65Filters ();
  void keyboardNavigation();
  void clickRouting();
  void hoverMarksTheRowAClickWouldCall();
  void fullPileupSelection();
  void filterToggleRequestsOneRedraw();
  void wantedDaysCanBeSetFromOutside();
  void wantedDaysKeysAreTheOnesActiveStationsUses();
  void themeFormattingAndDaysCalendarFollowNightRed();
};

void TestActiveStations::transitions()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  using Mode = ActiveStations::DisplayMode;
  auto const modes = {Mode::Standard, Mode::Q65, Mode::Q65Pileup, Mode::Fox};
  auto ready = widget.findChild<QCheckBox *>("cbReadyOnly");
  auto wanted = widget.findChild<QCheckBox *>("cbWantedOnly");
  auto label = widget.findChild<QLabel *>("label");
  auto header = widget.findChild<QLabel *>("header_label2");
  auto stack = widget.findChild<QStackedWidget *>("activeStationsStack");
  QVERIFY(ready && wanted && label && header && stack);

  for (auto previous : modes) {
    for (auto mode : modes) {
      widget.setupUi(previous);
      widget.setupUi(mode);
      bool const standard = mode == Mode::Standard;
      bool const fox = mode == Mode::Fox;
      bool const pileup = mode == Mode::Q65Pileup;
      QCOMPARE(stack->currentIndex(), standard ? 0 : 1);
      QCOMPARE(ready->isHidden(), fox || pileup);
      QCOMPARE(wanted->isHidden(), pileup);
      QCOMPARE(wanted->text(), fox ? QString("My call only") : QString("# Wanted only"));
      QCOMPARE(label->isHidden(), fox || pileup);
      QCOMPARE(label->text(), mode == Mode::Q65 ? QString("QSOs:") : QString("Rate:"));
      QCOMPARE(widget.findChild<QWidget *>("score")->isHidden(), !standard);
      QCOMPARE(widget.findChild<QWidget *>("sbMaxAge")->isHidden(), fox || pileup);
      QCOMPARE(header->text().contains("Fsked"), mode == Mode::Q65);
      QCOMPARE(header->text().contains("Age(h)"), pileup);
      QCOMPARE(header->text().contains("Message"), fox);
    }
  }
}

void TestActiveStations::narrowQ65Filters_data ()
{
  QTest::addColumn<bool> ("pageMargins");
  QTest::newRow ("default-margins") << false;
  QTest::newRow ("page-margins") << true;
}

void TestActiveStations::narrowQ65Filters ()
{
  QFETCH (bool, pageMargins);
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  QWidget host;
  host.setAttribute (Qt::WA_DontShowOnScreen);
  ActiveStations widget {&settings, QFont {}, &host};
  host.show ();
  widget.setupUi (ActiveStations::DisplayMode::Q65);
  auto * wanted = widget.findChild<QCheckBox *> ("cbWantedOnly");
  auto * ready = widget.findChild<QCheckBox *> ("cbReadyOnly");
  QVERIFY (wanted && ready);
  auto * page = wanted->parentWidget ();
  auto * list = page->findChild<QPlainTextEdit *> ();
  QVERIFY (list);
  if (pageMargins) page->setContentsMargins (3, 5, 7, 11);
  int const minimum = widget.layout ()->minimumHeightForWidth (300);
  QVERIFY (minimum > 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  QCOMPARE (minimum, page->layout ()->totalMinimumHeightForWidth (300));
#endif
  widget.resize (300, minimum);
  for (auto name : {"sbMaxAge", "cbWantedOnly", "cbReadyOnly", "cbWantedDays", "pbWantedDays"})
    {
      auto * control = page->findChild<QWidget *> (name);
      QVERIFY2 (control && control->isVisible (), name);
      QVERIFY2 (page->rect ().contains (control->geometry ()) && control->y () > list->geometry ().bottom (), name);
    }
  QVERIFY (ready->geometry ().bottom () < page->findChild<QCheckBox *> ("cbWantedDays")->y ());
  QVERIFY (wanted->width () >= wanted->sizeHint ().width ());
  QVERIFY (ready->width () >= ready->sizeHint ().width ());
  QVERIFY (!wanted->geometry ().intersects (ready->geometry ()));
}

void TestActiveStations::keyboardNavigation()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ToolWindowTestHost host;
  ActiveStations widget(&settings, QFont{}, &host);
  using Mode = ActiveStations::DisplayMode;
  widget.setupUi(Mode::Q65);
  widget.setWantedDays(true, {});
  host.checkTabOrder({"Active stations", "Maximum age (T/R periods)", "Wanted only",
                      "CQ only", "QSOs", "On days", "Choose days …"});
  widget.setupUi(Mode::Fox);
  host.checkTabOrder({"Active stations", "My call only"});
  widget.setupUi(Mode::Q65Pileup);
  host.checkTabOrder({"Active stations"});
}

void TestActiveStations::clickRouting()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  QSignalSpy station(&widget, &ActiveStations::callSandP);
  QSignalSpy hound(&widget, SIGNAL(queueActiveWindowHound(QString)));
  QVERIFY(station.isValid());
  QVERIFY(hound.isValid());
  auto editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);
  widget.setAttribute(Qt::WA_DontShowOnScreen);
  widget.show();
  auto * roster = widget.findChild<QTableView *>("callRosterTableView");
  QVERIFY(roster);
  QCOMPARE(widget.focusWidget(), roster);
  using Mode = ActiveStations::DisplayMode;
  widget.setupUi(Mode::Fox);
  QCOMPARE(widget.focusWidget(), editor);
  for (auto mode : {Mode::Fox, Mode::Q65, Mode::Q65Pileup}) {
    widget.displayRecentStations(mode, " 1. W1XYZ FN20\n 2. K1ABC FN42\n");
    widget.findChild<QLabel *>("header_label2")->setText("Translated heading");
    widget.findChild<QCheckBox *>("cbWantedOnly")->setText("Translated filter");
    station.clear();
    hound.clear();
    widget.setClickOK(true);
    editor->setFocus();
    QTest::keyClick(editor, Qt::Key_Down);
    QCOMPARE(editor->textCursor().blockNumber(), 1);
    QTest::keyClick(editor, Qt::Key_Right, Qt::ShiftModifier);
    QVERIFY(editor->textCursor().hasSelection());
    QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier,
                      QPoint(5, editor->viewport()->height() - 1));
    QCOMPARE(station.count() + hound.count(), 0);
    auto const point = editor->cursorRect(QTextCursor(editor->document()->findBlockByNumber(1))).center();
    widget.setClickOK(false);
    QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(station.count() + hound.count(), 0);
    widget.setClickOK(true);
    QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(hound.count(), mode == Mode::Fox ? 1 : 0);
    QCOMPARE(station.count(), mode == Mode::Fox ? 0 : 1);
    if (mode == Mode::Fox) QCOMPARE(hound.at(0).at(0).toString(), QString(" 2. K1ABC FN42"));
    else {
      QCOMPARE(station.at(0).at(0).toInt(), 2);
      QVERIFY(!station.at(0).at(1).toBool());
    }
    QTest::mouseDClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(hound.count(), mode == Mode::Fox ? 1 : 0);
    if (mode == Mode::Q65) {
      QCOMPARE(station.count(), 2);
      QCOMPARE(station.last().at(0).toInt(), 2);
      QVERIFY(station.last().at(1).toBool());

      auto const first = editor->cursorRect(QTextCursor(editor->document()->firstBlock())).center();
      QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, first);
      QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier, point);
      QCOMPARE(station.count(), 4);
      QCOMPARE(station.last().at(0).toInt(), -2);
      QVERIFY(!station.last().at(1).toBool());
      QTest::mouseDClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier, point);
      QCOMPARE(station.count(), 5);
      QCOMPARE(station.last().at(0).toInt(), -2);
      QVERIFY(station.last().at(1).toBool());

      QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier, point);
      widget.displayRecentStations(mode, " 1. W1XYZ FN20\n 2. W9XYZ EN50\n");
      QTest::mouseDClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier, point);
      QCOMPARE(station.count(), 6);
    } else {
      QCOMPARE(station.count(), mode == Mode::Fox ? 0 : 1);
    }
    if (mode == Mode::Q65Pileup) {
      QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier, point);
      QCOMPARE(station.count(), 2);
      QCOMPARE(station.last().at(0).toInt(), -2);
    }
  }
}

// The row a click would call is highlighted, follows redraws, and is not marked
// while clicks are refused or the pointer is elsewhere.
void TestActiveStations::hoverMarksTheRowAClickWouldCall()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  auto editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);
  widget.setAttribute(Qt::WA_DontShowOnScreen);
  widget.show();
  using Mode = ActiveStations::DisplayMode;
  widget.displayRecentStations(Mode::Q65, " 1. W1XYZ FN20\n 2. K1ABC FN42\n");
  widget.setClickOK(true);
  auto const point = editor->cursorRect(QTextCursor(editor->document()->findBlockByNumber(1))).center();
  auto const moveTo = [editor](QPoint const& at) {
    QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(editor->viewport()->mapToGlobal(at)),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(editor->viewport(), &move);
  };
  auto const markedRow = [editor] {
    auto const marks = editor->extraSelections();
    return marks.size() == 1 ? marks.first().cursor.blockNumber() : -1;
  };
  // The mark takes the focused window's colour even while the window is not.
  auto palette = editor->palette();
  palette.setColor(QPalette::Active, QPalette::Highlight, Qt::blue);
  palette.setColor(QPalette::Inactive, QPalette::Highlight, Qt::lightGray);
  editor->setPalette(palette);
  moveTo(point);
  QCOMPARE(markedRow(), 1);
  QCOMPARE(editor->extraSelections().first().format.background().color().rgb(), QColor{Qt::blue}.rgb());
  QCOMPARE(editor->viewport()->cursor().shape(), Qt::PointingHandCursor);
  widget.setClickOK(false);
  QCOMPARE(markedRow(), -1);
  widget.setClickOK(true);
  QCOMPARE(markedRow(), 1);
  widget.displayRecentStations(Mode::Q65, " 1. W1XYZ FN20\n 2. W9XYZ EN50\n");
  QCOMPARE(markedRow(), 1);
  moveTo(QPoint(5, editor->viewport()->height() - 1));
  QCOMPARE(markedRow(), -1);
  QCOMPARE(editor->viewport()->cursor().shape(), Qt::IBeamCursor);
  moveTo(point);
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(editor->viewport(), &leave);
  QCOMPARE(markedRow(), -1);
}

void TestActiveStations::fullPileupSelection()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  QSignalSpy station(&widget, &ActiveStations::callSandP);
  QVERIFY(station.isValid());
  auto editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);
  QString rows;
  for (int row = 1; row <= Q65_CALLER_CAPACITY; ++row) {
    rows += QString("%1.  1500  K1ABC  FN42   10    0.0\n").arg(row, 2);
  }
  widget.setClickOK(false);
  widget.displayRecentStations(ActiveStations::DisplayMode::Q65Pileup, rows);
  widget.setAttribute(Qt::WA_DontShowOnScreen);
  widget.show();
  auto cursor = editor->textCursor();
  cursor.movePosition(QTextCursor::Start);
  for (int row = 1; row < Q65_CALLER_CAPACITY; ++row) {
    QVERIFY(cursor.movePosition(QTextCursor::NextBlock));
  }
  editor->setTextCursor(cursor);
  station.clear();
  widget.setClickOK(true);
  QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, editor->cursorRect().center());
  QCOMPARE(station.count(), 1);
  QCOMPARE(station.at(0).at(0).toInt(), Q65_CALLER_CAPACITY);
}

void TestActiveStations::filterToggleRequestsOneRedraw()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  widget.setupUi(ActiveStations::DisplayMode::Q65);
  QSignalSpy redraws(&widget, SIGNAL(activeStationsDisplay()));
  QVERIFY(redraws.isValid());

  for (auto name : {"cbWantedOnly", "cbReadyOnly"}) {
    auto box = widget.findChild<QCheckBox *>(name);
    QVERIFY(box);
    redraws.clear();
    box->toggle();
    QCOMPARE(redraws.count(), 1);
    box->toggle();
    QCOMPARE(redraws.count(), 2);
  }
}

// LiveCQView shares the "on days" box and the days: set from outside they update the window as a
// click does (a redraw in the Q65 view, the only one that has the box), without saying that they
// were edited here; edits here are signalled, from the box and from the calendar.
void TestActiveStations::wantedDaysCanBeSetFromOutside()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  QSet<QDate> const days {QDate(2026, 11, 28)};
  QSignalSpy edited(&widget, &ActiveStations::wantedDaysEdited);
  QSignalSpy display(&widget, SIGNAL(activeStationsDisplay()));
  widget.setWantedDays(true, days);                // the standard view has no such box: no redraw
  QVERIFY(widget.wantedDaysOn());
  QCOMPARE(widget.wantedDays(), days);
  QCOMPARE(widget.chosenDays(), days);
  QCOMPARE(widget.findChild<QToolButton *>("pbWantedDays")->text(), QString("1 day"));
  QVERIFY(widget.findChild<QToolButton *>("pbWantedDays")->isEnabled());
  QCOMPARE(edited.count(), 0);
  QCOMPARE(display.count(), 0);

  widget.setupUi(ActiveStations::DisplayMode::Q65);
  auto const redraws = display.count();
  QSet<QDate> const other {QDate(2026, 11, 29), QDate(2026, 11, 30)};
  widget.setWantedDays(true, other);               // the days alone changed
  QCOMPARE(widget.wantedDays(), other);
  QCOMPARE(widget.findChild<QToolButton *>("pbWantedDays")->text(), QString("2 days"));
  QCOMPARE(display.count(), redraws + 1);          // redrawn, as for a click
  QCOMPARE(edited.count(), 0);
  widget.setWantedDays(true, other);               // as it is: nothing
  QCOMPARE(display.count(), redraws + 1);

  widget.findChild<QCheckBox *>("cbWantedDays")->setChecked(false);      // the user
  QCOMPARE(edited.count(), 1);
  QVERIFY(widget.wantedDays().isEmpty());
  QCOMPARE(widget.chosenDays(), other);

  widget.findChild<QCheckBox *>("cbWantedDays")->setChecked(true);
  QCOMPARE(edited.count(), 2);
  widget.findChild<QToolButton *>("pbWantedDays")->click();             // the calendar: a day is added
  QFrame * popup = nullptr;
  for (auto * top : QApplication::topLevelWidgets()) {
    if (auto * frame = qobject_cast<QFrame *>(top); frame && frame->windowType() == Qt::Popup) popup = frame;
  }
  QVERIFY(popup);
  for (auto * cell : popup->findChildren<QToolButton *>()) {
    auto const day = cell->property("day").toDate();
    if (cell->isEnabled() && day == QDate(2026, 11, 15)) {   // the month of the newest chosen day is shown
      QCOMPARE(cell->accessibleName(), QLocale().toString(day, QLocale::LongFormat));
      QVERIFY(!cell->isChecked());
      QTest::keyClick(cell, Qt::Key_Space);
      QVERIFY(cell->isChecked());
      break;
    }
  }
  popup->close();
  QCOMPARE(edited.count(), 3);
  QCOMPARE(widget.chosenDays().size(), 3);
}

// The keys WantedDaysControl keeps are the ones Active Stations reads and writes.
void TestActiveStations::wantedDaysKeysAreTheOnesActiveStationsUses()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  QSet<QDate> const days {QDate(2026, 11, 28), QDate(2026, 11, 29)};
  WantedDaysControl::save(&settings, "ActiveStations", {true, days});
  {
    ActiveStations widget(&settings, QFont{});
    QVERIFY(widget.wantedDaysOn());
    QCOMPARE(widget.chosenDays(), days);
    widget.setWantedDays(false, {QDate(2026, 12, 1)});
  }                                                // writes its settings
  auto const loaded = WantedDaysControl::load(&settings, "ActiveStations");
  QVERIFY(!loaded.on);
  QCOMPARE(loaded.days, (QSet<QDate> {QDate(2026, 12, 1)}));
}

void TestActiveStations::themeFormattingAndDaysCalendarFollowNightRed()
{
  Theme theme{*qApp};
  auto const font = qApp->font();
  auto const restore = qScopeGuard([&] {
    theme.apply(Theme::Id::Light, font);
    qApp->setStyleSheet({});
  });

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, font);
  widget.resize(480, 260);
  auto * editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);

  QString const sample =
    " 1.  1200  1200  -14  60A  K1ABC   FN42  1  2\n"
    " 2.  1500  1500  -11  30A  W9XYZ   EN52  1  1\n";

  theme.apply(Theme::Id::Light, font);
  widget.displayRecentStations(ActiveStations::DisplayMode::Q65, sample);
  auto firstBlock = editor->document()->firstBlock();
  auto secondBlock = firstBlock.next();
  QVERIFY(firstBlock.isValid() && secondBlock.isValid());
  QTextCursor cursor(editor->document());
  cursor.setPosition(firstBlock.position() + 1);
  QCOMPARE(cursor.charFormat().background().style(), Qt::NoBrush);
  QCOMPARE(cursor.charFormat().foreground().style(), Qt::NoBrush);
  cursor.setPosition(secondBlock.position() + 1);
  QCOMPARE(cursor.charFormat().background().color(), QColor{Qt::yellow});
  QCOMPARE(cursor.charFormat().foreground().color(), QColor{Qt::black});

  theme.apply(Theme::Id::Dark, font);
  widget.refreshThemeColors();
  cursor.setPosition(secondBlock.position() + 1);
  QCOMPARE(cursor.charFormat().background().color(),
           Theme::textColors(Theme::Text::Transmitted, Theme::Id::Dark).background);
  QCOMPARE(cursor.charFormat().foreground().color(),
           Theme::textColors(Theme::Text::Transmitted, Theme::Id::Dark).foreground);

  theme.apply(Theme::Id::NightRed, font);
  widget.refreshThemeColors();
  auto const isRedOnly = [](QColor const& c) { return c.isValid() && !c.green() && !c.blue(); };
  auto const stationImage = editor->viewport()->grab().toImage();
  for (int y = 0; y < stationImage.height(); ++y) {
    for (int x = 0; x < stationImage.width(); ++x) {
      auto const px = stationImage.pixelColor(x, y);
      QVERIFY2(isRedOnly(px), qPrintable(QString("(%1,%2) %3").arg(x).arg(y).arg(px.name())));
    }
  }

  // The hovered row stays readable and red.
  widget.setClickOK(true);
  auto const at = editor->cursorRect(QTextCursor(editor->document()->firstBlock())).center();
  QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(editor->viewport()->mapToGlobal(at)),
                   Qt::NoButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(editor->viewport(), &move);
  auto const marks = editor->extraSelections();
  QCOMPARE(marks.size(), 1);
  auto const background = marks.first().format.background().color();
  auto const foreground = marks.first().format.foreground().color();
  QVERIFY(isRedOnly(background) && background.alpha() == 255);
  QVERIFY2(Theme::contrastRatio(background, foreground) >= 4.5,
           qPrintable(background.name() + " / " + foreground.name()));

  auto const today = QDateTime::currentDateTimeUtc().date();
  QSet<QDate> days{today.addDays(-1)};
  auto * anchor = widget.findChild<QToolButton *>("pbWantedDays");
  QVERIFY(anchor);
  DaysCalendar::show(anchor, &days, {}, "none");
  QFrame * popup = nullptr;
  for (auto * top : QApplication::topLevelWidgets()) {
    if (auto * frame = qobject_cast<QFrame *>(top); frame && frame->windowType() == Qt::Popup) {
      popup = frame;
      break;
    }
  }
  QVERIFY(popup);
  auto const cells = popup->findChildren<QToolButton *>();
  QVERIFY(!cells.isEmpty());
  for (auto * cell : cells) {
    if (!cell->property("day").toDate().isValid()) continue;
    auto const cellImage = cell->grab().toImage();
    for (int y = 0; y < cellImage.height(); ++y) {
      for (int x = 0; x < cellImage.width(); ++x) {
        auto const px = cellImage.pixelColor(x, y);
        QVERIFY2(isRedOnly(px), qPrintable(QString("%1 (%2,%3) %4")
          .arg(cell->text()).arg(x).arg(y).arg(px.name())));
      }
    }
  }
  popup->close();
}

QTEST_MAIN(TestActiveStations)
#include "test_active_stations.moc"
