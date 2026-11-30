// -*- Mode: C++ -*-
#ifndef WSJTX_WIDGETS_WANTED_DAYS_CONTROL_HPP
#define WSJTX_WIDGETS_WANTED_DAYS_CONTROL_HPP

#include <QDate>
#include <QSet>
#include <QString>
#include <QWidget>

class QCheckBox;
class QSettings;
class QToolButton;

//
// WantedDaysControl - the "On days" box with its day button, as in Active Stations.
//
// When the box is checked only the QSOs made on the chosen days (UTC) count as worked, for
// example the days of a contest; the button opens a month calendar (DaysCalendar) to choose
// them.  With the box not checked, or no day chosen, every QSO counts.
//
class WantedDaysControl final
  : public QWidget
{
  Q_OBJECT

public:
  // The box and the days, as Active Stations keeps them in its settings group.
  struct Choice
  {
    bool on {false};
    QSet<QDate> days;
  };

  static Choice load (QSettings *, QString const& group);
  static void save (QSettings *, QString const& group, Choice const&);

  explicit WantedDaysControl (QWidget * parent = nullptr);

  bool on () const;
  // The days that count: the chosen ones when the box is checked, else none (every QSO counts).
  QSet<QDate> days () const;
  Choice choice () const;
  // Set from outside (the other window, a saved choice): changed () is not emitted.
  void set (Choice const&);

  // The box or the days were changed by the user.
  Q_SIGNAL void changed ();

private:
  void show_days ();

  QCheckBox * box_;
  QToolButton * button_;
  QSet<QDate> days_;
};

#endif
