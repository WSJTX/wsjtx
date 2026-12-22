#include "WantedDaysControl.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QSettings>
#include <QSignalBlocker>
#include <QStringList>
#include <QToolButton>

#include "DaysCalendar.hpp"
#include "SettingsGroup.hpp"

#include "moc_WantedDaysControl.cpp"

WantedDaysControl::Choice WantedDaysControl::load (QSettings * settings, QString const& group)
{
  Choice choice;
  SettingsGroup g {settings, group};
  choice.on = settings->value ("WantedDays", false).toBool ();
  for (auto const& text : settings->value ("WantedDayList").toStringList ())
    {
      auto const day = QDate::fromString (text, Qt::ISODate);
      if (day.isValid ()) choice.days.insert (day);
    }
  return choice;
}

void WantedDaysControl::save (QSettings * settings, QString const& group, Choice const& choice)
{
  SettingsGroup g {settings, group};
  settings->setValue ("WantedDays", choice.on);
  QStringList days;
  for (auto const& day : DaysCalendar::sorted (choice.days)) days << day.toString (Qt::ISODate);
  settings->setValue ("WantedDayList", days);
}

WantedDaysControl::WantedDaysControl (QWidget * parent)
  : QWidget {parent}
  , box_ {new QCheckBox {tr ("On days")}}
  , button_ {new QToolButton}
{
  box_->setObjectName ("wantedDaysBox");
  button_->setObjectName ("wantedDaysButton");
  box_->setFocusPolicy (Qt::StrongFocus);
  button_->setFocusPolicy (Qt::StrongFocus);
  box_->setToolTip (tr ("<html><head/><body><p>Check to count only QSOs made on the chosen days (UTC) as worked, "
                        "for example the days of a contest. <i>Only wanted</i> then means not worked on this "
                        "band on those days.</p><p>The box and the days are shared with <i>Active Stations</i>.</p>"
                        "</body></html>"));
  box_->setMinimumWidth (1);               // may be squeezed, like the other controls
  button_->setMinimumWidth (1);
  auto * layout = new QHBoxLayout {this};
  layout->setContentsMargins (0, 0, 0, 0);
  layout->addWidget (box_);
  layout->addWidget (button_);
  connect (box_, &QCheckBox::toggled, this, [this] {
      show_days ();
      Q_EMIT changed ();
    });
  connect (button_, &QToolButton::clicked, this, [this] {
      DaysCalendar::show (button_, &days_, [this] {
          show_days ();
          Q_EMIT changed ();
        }, tr ("No days chosen: every QSO counts."));
    });
  show_days ();
}

bool WantedDaysControl::on () const
{
  return box_->isChecked ();
}

QSet<QDate> WantedDaysControl::days () const
{
  return box_->isChecked () ? days_ : QSet<QDate> {};
}

WantedDaysControl::Choice WantedDaysControl::choice () const
{
  return {box_->isChecked (), days_};
}

void WantedDaysControl::set (Choice const& choice)
{
  {
    QSignalBlocker block {box_};
    box_->setChecked (choice.on);
  }
  days_ = choice.days;
  show_days ();
}

// The button's text and tooltip: how many days are chosen, and which.
void WantedDaysControl::show_days ()
{
  auto const n = days_.size ();
  button_->setText (n == 0 ? tr ("Choose days …") : n == 1 ? tr ("1 day") : tr ("%1 days").arg (n));
  button_->setToolTip (tr ("<html><head/><body><p>Days (UTC) whose QSOs count as worked: %1.</p>"
                           "<p>Click to change.</p></body></html>")
                       .arg (DaysCalendar::text (days_, tr ("none"))));
  button_->setEnabled (box_->isChecked ());
}
