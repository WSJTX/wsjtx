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

  // Native styles can extend a checkbox beyond its layout item. A wrapped
  // row needs the entire control rectangle to stay clear of the next row.
  void addControl (QWidget * control)
  {
    control->setAttribute (Qt::WA_LayoutUsesWidgetRect);
    addWidget (control);
  }

  bool hasHeightForWidth () const override { return true; }
  int heightForWidth (int width) const override
  {
    return width >= sizeHint ().width () ? sizeHint ().height () : wrap ({0, 0, width, 0}, false);
  }

  int minimumHeightForWidth (int width) const override { return heightForWidth (width); }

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
    // A style with per-control spacing can report -1 for the whole layout.
    int const gap = qMax (0, spacing ());
    int x = 0, y = 0, height = 0;
    for (int i = 0; i < count (); ++i)
      {
        auto * item = itemAt (i);
        if (item->isEmpty ()) continue;
        auto const size = item->sizeHint ();
        if (x && x + size.width () > available.width ())
          {
            y += height + gap;
            x = height = 0;
          }
        if (apply)
          {
            QRect const cell {available.x () + x, available.y () + y,
                              qMin (available.width (), size.width ()), size.height ()};
            item->setGeometry (QStyle::visualRect (parentWidget ()->layoutDirection (), available, cell));
          }
        x += size.width () + gap;
        height = qMax (height, size.height ());
      }
    return margins.top () + y + height + margins.bottom ();
  }
};

#endif
