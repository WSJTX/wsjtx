#ifndef DATE_TIME_EDIT_HPP_
#define DATE_TIME_EDIT_HPP_

#include <QDateTimeEdit>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QTimeZone>
#endif

class QWidget;

//
// DateTimeEdit - format includes seconds
//
class DateTimeEdit final
  : public QDateTimeEdit
{
public:
  explicit DateTimeEdit (QWidget * parent = nullptr)
    : QDateTimeEdit {parent}
  {
    setDisplayFormat (locale ().dateFormat (QLocale::ShortFormat) + " hh:mm:ss");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    setTimeZone (QTimeZone::UTC);
#else
    setTimeSpec (Qt::UTC);
#endif
  }
};

#endif
