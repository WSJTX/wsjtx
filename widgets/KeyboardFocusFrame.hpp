// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef KEYBOARDFOCUSFRAME_HPP
#define KEYBOARDFOCUSFRAME_HPP

#include <QEvent>
#include <QFrame>

// Some styles omit the focus cue on sliders, tab bars and selectable labels.
// Draw above the control without changing its native style or size hint.
class KeyboardFocusFrame final : public QFrame
{
public:
  explicit KeyboardFocusFrame (QWidget * control) : QFrame {control}
  {
    setAttribute (Qt::WA_TransparentForMouseEvents);
    setStyleSheet (QStringLiteral ("border: 2px solid palette(highlight); border-radius: 4px;"));
    hide ();
    control->installEventFilter (this);
  }

private:
  bool eventFilter (QObject *, QEvent * event) override
  {
    switch (event->type ())
      {
      case QEvent::FocusIn:
        setGeometry (parentWidget ()->rect ());
        raise ();
        show ();
        break;
      case QEvent::FocusOut:
        hide ();
        break;
      case QEvent::Resize:
        setGeometry (parentWidget ()->rect ());
        break;
      default:
        break;
      }
    return false;
  }
};

#endif
