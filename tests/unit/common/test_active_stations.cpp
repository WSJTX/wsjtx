#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>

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
  void clickRouting();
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

void TestActiveStations::clickRouting()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  QSignalSpy station(&widget, SIGNAL(callSandP(int)));
  QSignalSpy hound(&widget, SIGNAL(queueActiveWindowHound(QString)));
  QVERIFY(station.isValid());
  QVERIFY(hound.isValid());
  auto editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);
  using Mode = ActiveStations::DisplayMode;
  for (auto mode : {Mode::Fox, Mode::Q65, Mode::Q65Pileup}) {
    widget.displayRecentStations(mode, " 2. K1ABC FN42\n");
    widget.findChild<QLabel *>("header_label2")->setText("Translated heading");
    widget.findChild<QCheckBox *>("cbWantedOnly")->setText("Translated filter");
    widget.setClickOK(false);
    editor->moveCursor(QTextCursor::Start);
    station.clear();
    hound.clear();
    QVERIFY(QMetaObject::invokeMethod(&widget, "on_textEdit_clicked", Qt::DirectConnection));
    QCOMPARE(station.count() + hound.count(), 0);
    widget.setClickOK(true);
    QVERIFY(QMetaObject::invokeMethod(&widget, "on_textEdit_clicked", Qt::DirectConnection));
    QCOMPARE(hound.count(), mode == Mode::Fox ? 1 : 0);
    QCOMPARE(station.count(), mode == Mode::Fox ? 0 : 1);
    if (mode == Mode::Fox) QCOMPARE(hound.at(0).at(0).toString(), QString(" 2. K1ABC FN42"));
    else QCOMPARE(station.at(0).at(0).toInt(), 2);
  }
}

void TestActiveStations::fullPileupSelection()
{
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
  ActiveStations widget(&settings, QFont{});
  QSignalSpy station(&widget, SIGNAL(callSandP(int)));
  QVERIFY(station.isValid());
  auto editor = widget.findChild<QPlainTextEdit *>("RecentStationsPlainTextEdit");
  QVERIFY(editor);
  QString rows;
  for (int row = 1; row <= Q65_CALLER_CAPACITY; ++row) {
    rows += QString("%1.  1500  K1ABC  FN42   10    0.0\n").arg(row, 2);
  }
  widget.setClickOK(false);
  widget.displayRecentStations(ActiveStations::DisplayMode::Q65Pileup, rows);
  auto cursor = editor->textCursor();
  cursor.movePosition(QTextCursor::Start);
  for (int row = 1; row < Q65_CALLER_CAPACITY; ++row) {
    QVERIFY(cursor.movePosition(QTextCursor::NextBlock));
  }
  editor->setTextCursor(cursor);
  station.clear();
  widget.setClickOK(true);
  QVERIFY(QMetaObject::invokeMethod(&widget, "on_textEdit_clicked", Qt::DirectConnection));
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
      cell->click();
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
