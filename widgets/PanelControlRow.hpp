// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PANEL_CONTROL_ROW_HPP
#define PANEL_CONTROL_ROW_HPP

#include <QHBoxLayout>
#include <QStyle>
#include <QWidget>

// Keep the normal stretches and alignment in a wide panel. In a narrow
// panel wrap at control boundaries instead of squeezing labels off buttons.
class PanelControlRow final : public QHBoxLayout
{
public:
  using QHBoxLayout::QHBoxLayout;

  bool hasHeightForWidth () const override { return true; }
  int heightForWidth (int width) const override
  {
    return width >= sizeHint ().width () ? sizeHint ().height () : wrap ({0, 0, width, 0}, false);
  }

  QSize minimumSize () const override
  {
    QSize size {0, 0};
    for (int i = 0; i < count (); ++i)
      if (!itemAt (i)->isEmpty ()) size = size.expandedTo (itemAt (i)->minimumSize ());
    return size.grownBy (contentsMargins ());
  }

  void setGeometry (QRect const& rect) override
  {
    if (rect.width () >= sizeHint ().width ())
      QHBoxLayout::setGeometry (rect);
    else
      {
        QLayout::setGeometry (rect);
        wrap (rect, true);
      }
  }

private:
  int wrap (QRect const& rect, bool apply) const
  {
    auto const margins = contentsMargins ();
    auto const available = rect.marginsRemoved (margins);
    int x = 0, y = 0, height = 0;
    for (int i = 0; i < count (); ++i)
      {
        auto * item = itemAt (i);
        if (item->isEmpty ()) continue;
        auto const size = item->sizeHint ();
        if (x && x + size.width () > available.width ())
          {
            y += height + spacing ();
            x = height = 0;
          }
        if (apply)
          {
            QRect const cell {available.x () + x, available.y () + y,
                              qMin (available.width (), size.width ()), size.height ()};
            item->setGeometry (QStyle::visualRect (parentWidget ()->layoutDirection (), available, cell));
          }
        x += size.width () + spacing ();
        height = qMax (height, size.height ());
      }
    return margins.top () + y + height + margins.bottom ();
  }
};

#endif
