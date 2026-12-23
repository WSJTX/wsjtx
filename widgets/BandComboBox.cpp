#include "BandComboBox.hpp"

#include <QAbstractItemView>
#include <QLineEdit>
#include <QScrollBar>
#include <QStyleOptionComboBox>
#include "models/Bands.hpp"
#include "models/FrequencyList.hpp"

BandComboBox::BandComboBox (QWidget * parent)
  : QComboBox {parent}
{
}

void BandComboBox::updateMinimumWidth (Bands const& bands)
{
  // The popup lists frequencies, but the editor normally shows a band name.
  ensurePolished ();
  auto const * editor = lineEdit ();
  auto const metrics = editor ? editor->fontMetrics () : fontMetrics ();
  int width = metrics.horizontalAdvance (Bands::oob ());
  for (auto const& band : bands)
    width = qMax (width, metrics.horizontalAdvance (band));

  QStyleOptionComboBox option;
  initStyleOption (&option);
  setMinimumWidth (style ()->sizeFromContents (
    QStyle::CT_ComboBox, &option, {width, metrics.height ()}, this).width ());
}

// Fix up broken QComboBox item view rendering which doesn't allow for
// a vertical scroll bar in width calculations and ends up eliding the
// item text.
void BandComboBox::showPopup ()
{
  auto minimum_width = view ()->sizeHintForColumn (FrequencyList_v2_101::frequency_mhz_column);
  if (count () > maxVisibleItems ())
    {
      // for some as yet unknown reason, in FT8 mode the scrollbar
      // width is oversize on the first call here
      minimum_width += view ()->verticalScrollBar ()->width ();
    }
  view ()->setMinimumWidth (minimum_width);
  QComboBox::showPopup ();
}
