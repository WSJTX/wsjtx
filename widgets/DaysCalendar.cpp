#include "DaysCalendar.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPalette>
#include <QPushButton>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>

#include "Theme.hpp"

namespace DaysCalendar
{
  QVector<QDate> sorted (QSet<QDate> const& days)
  {
    QVector<QDate> result {days.begin (), days.end ()};
    std::sort (result.begin (), result.end ());
    return result;
  }

  QString text (QSet<QDate> const& days, QString const& none_text)
  {
    if (days.isEmpty ()) return none_text;
    QStringList result;
    for (auto const& day : sorted (days)) result << day.toString (Qt::ISODate);
    return result.join (", ");
  }

  void show (QWidget * anchor, QSet<QDate> * days, std::function<void ()> changed, QString const& none_text)
  {
    auto popup = new QFrame {anchor, Qt::Popup};
    popup->setAttribute (Qt::WA_DeleteOnClose);
    popup->setFrameStyle (QFrame::Box | QFrame::Plain);
    auto layout = new QVBoxLayout {popup};

    auto header = new QHBoxLayout;
    auto previous = new QToolButton {popup};
    previous->setArrowType (Qt::LeftArrow);
    previous->setAccessibleName (QCoreApplication::translate ("DaysCalendar", "Previous month"));
    previous->setFocusPolicy (Qt::StrongFocus);
    auto title = new QLabel {popup};
    title->setAlignment (Qt::AlignCenter);
    auto next = new QToolButton {popup};
    next->setArrowType (Qt::RightArrow);
    next->setAccessibleName (QCoreApplication::translate ("DaysCalendar", "Next month"));
    next->setFocusPolicy (Qt::StrongFocus);
    header->addWidget (previous);
    header->addWidget (title, 1);
    header->addWidget (next);
    layout->addLayout (header);

    auto grid = new QGridLayout;
    grid->setSpacing (2);
    QLocale const english {QLocale::English};
    // Day names stay English, but the week starts where this machine's locale
    // says: Sunday in the US, Monday in much of Europe. Qt numbers days
    // 1 (Monday) to 7 (Sunday).
    int const week_start = QLocale::system ().firstDayOfWeek ();
    auto const day_number = [week_start] (int column) {
      return (week_start - 1 + column) % 7 + 1;
    };
    for (int column = 0; column < 7; ++column)
      {
        auto name = new QLabel {english.dayName (day_number (column), QLocale::ShortFormat).left (2), popup};
        name->setAlignment (Qt::AlignCenter);
        grid->addWidget (name, 0, column);
      }
    QVector<QToolButton *> cells;
    for (int i = 0; i < 42; ++i)
      {
        auto cell = new QToolButton {popup};
        cell->setCheckable (true);
        cell->setFocusPolicy (Qt::StrongFocus);
        cell->setFixedSize (32, 24);
        cell->setAutoRaise (true);
        grid->addWidget (cell, 1 + i / 7, i % 7);
        cells << cell;
      }
    layout->addLayout (grid);

    auto list = new QLabel {popup};
    list->setWordWrap (true);
    list->setMaximumWidth (7 * 34);
    layout->addWidget (list);
    auto buttons = new QHBoxLayout;
    auto clear = new QPushButton {QCoreApplication::translate ("DaysCalendar", "Clear"), popup};
    auto close = new QPushButton {QCoreApplication::translate ("DaysCalendar", "Close"), popup};
    clear->setFocusPolicy (Qt::StrongFocus);
    close->setFocusPolicy (Qt::StrongFocus);
    buttons->addWidget (clear);
    buttons->addStretch ();
    buttons->addWidget (close);
    layout->addLayout (buttons);

    // The month shown: that of the newest chosen day, else this month (UTC).
    auto const today = QDateTime::currentDateTimeUtc ().date ();
    auto const chosen = sorted (*days);
    auto const start = chosen.isEmpty () ? today : chosen.last ();
    auto month = std::make_shared<QDate> (start.year (), start.month (), 1);

    auto refresh = [=] {
      title->setText (english.toString (*month, "MMMM yyyy"));
      auto const first = month->addDays (-((month->dayOfWeek () - week_start + 7) % 7));
      auto const light = Theme::activeId () == Theme::Id::Light && !Theme::systemContrast ();
      auto const accent = light ? QColor {"#0050c0"} : popup->palette ().color (QPalette::Highlight);
      auto const accent_text = light ? QColor {Qt::white} : popup->palette ().color (QPalette::HighlightedText);
      for (int i = 0; i < cells.size (); ++i)
        {
          auto const day = first.addDays (i);
          auto cell = cells[i];
          bool const inMonth = day.month () == month->month ();
          cell->setText (inMonth ? QString::number (day.day ()) : QString {});
          cell->setEnabled (inMonth);
          cell->setAccessibleName (inMonth ? QLocale ().toString (day, QLocale::LongFormat) : QString {});
          cell->setChecked (inMonth && days->contains (day));
          cell->setProperty ("day", day);
          QString style;
          if (cell->isChecked ())
            style = QStringLiteral ("QToolButton{background:%1;color:%2;font-weight:bold;border:1px solid %1}"
                                    "QToolButton:focus{border:2px solid %2}").arg (accent.name (), accent_text.name ());
          else if (inMonth && day == today)
            style = QStringLiteral ("QToolButton{border:1px solid %1}").arg (accent.name ());
          if (!cell->isChecked ()) style += QStringLiteral ("QToolButton:focus{border:2px solid palette(text)}");
          cell->setStyleSheet (style);
        }
      list->setText (days->isEmpty () ? none_text : text (*days, {}));
    };
    auto on_change = [=] {
      refresh ();
      if (changed) changed ();
    };
    for (auto cell : cells)
      {
        QObject::connect (cell, &QToolButton::clicked, popup, [=] {
            auto const day = cell->property ("day").toDate ();
            if (!days->remove (day)) days->insert (day);
            on_change ();
          });
      }
    QObject::connect (previous, &QToolButton::clicked, popup, [=] {*month = month->addMonths (-1); refresh ();});
    QObject::connect (next, &QToolButton::clicked, popup, [=] {*month = month->addMonths (1); refresh ();});
    QObject::connect (clear, &QPushButton::clicked, popup, [=] {days->clear (); on_change ();});
    QObject::connect (close, &QPushButton::clicked, popup, &QWidget::close);
    refresh ();
    popup->adjustSize ();
    popup->move (anchor->mapToGlobal (QPoint {0, anchor->height ()}));
    popup->show ();
  }
}
