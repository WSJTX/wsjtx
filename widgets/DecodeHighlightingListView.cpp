#include "DecodeHighlightingListView.hpp"

#include <QAction>
#include <QColorDialog>
#include <QStyledItemDelegate>

#include "models/DecodeHighlightingModel.hpp"
#include "MessageBox.hpp"
#include "Theme.hpp"

#include "moc_DecodeHighlightingListView.cpp"

namespace
{
  class HighlightPreviewDelegate final : public QStyledItemDelegate
  {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

  protected:
    void initStyleOption (QStyleOptionViewItem * option, QModelIndex const& index) const override
    {
      QStyledItemDelegate::initStyleOption (option, index);
      DecodeHighlightingModel::HighlightInfo const item {
        static_cast<DecodeHighlightingModel::Highlight> (index.data (DecodeHighlightingModel::TypeRole).toInt ()),
        true, index.data (Qt::ForegroundRole).value<QBrush> (), option->backgroundBrush};
      auto const colors = Theme::renderText (DecodeHighlightingModel::presentation (item));
      option->backgroundBrush = colors.background.isValid () ? QBrush {colors.background} : QBrush {};
      auto const foreground = Theme::effectiveForeground (colors.background, colors.foreground);
      if (foreground.isValid ()) option->palette.setColor (QPalette::Text, foreground);
    }
  };
}

DecodeHighlightingListView::DecodeHighlightingListView (QWidget * parent)
  : QListView {parent}
{
  setItemDelegate (new HighlightPreviewDelegate {this});
  auto * fg_colour_action = new QAction {tr ("&Foreground color ..."), this};
  fg_colour_action->setProperty ("opensColorPicker", true);
  addAction (fg_colour_action);
  connect (fg_colour_action, &QAction::triggered, [this] (bool /*checked*/) {
      auto const& index = currentIndex ();
      if (!model () || !index.isValid ())
        {
          return;
        }
      auto colour = QColorDialog::getColor (model ()->data (index, Qt::ForegroundRole).value<QBrush> ().color ()
                                            , this
                                            , tr ("Choose %1 Foreground Color")
                                                .arg (model ()->data (index).toString ()));
      if (colour.isValid ())
        {
          model ()->setData (index, QBrush {colour}, Qt::ForegroundRole);
        }
    });

  auto * unset_fg_colour_action = new QAction {tr ("&Unset foreground color"), this};
  addAction (unset_fg_colour_action);
  connect (unset_fg_colour_action, &QAction::triggered, [this] (bool /*checked*/) {
      auto const& index = currentIndex ();
      if (model () && index.isValid ())
        {
          model ()->setData (index, QBrush {}, Qt::ForegroundRole);
        }
    });

  auto * bg_colour_action = new QAction {tr ("&Background color ..."), this};
  bg_colour_action->setProperty ("opensColorPicker", true);
  addAction (bg_colour_action);
  connect (bg_colour_action, &QAction::triggered, [this] (bool /*checked*/) {
      auto const& index = currentIndex ();
      if (!model () || !index.isValid ())
        {
          return;
        }
      auto colour = QColorDialog::getColor (model ()->data (index, Qt::BackgroundRole).value<QBrush> ().color ()
                                            , this
                                            , tr ("Choose %1 Background Color")
                                                .arg (model ()->data (index).toString ()));
      if (colour.isValid ())
        {
          model ()->setData (index, QBrush {colour}, Qt::BackgroundRole);
        }
    });

  auto * unset_bg_colour_action = new QAction {tr ("U&nset background color"), this};
  addAction (unset_bg_colour_action);
  connect (unset_bg_colour_action, &QAction::triggered, [this] (bool /*checked*/) {
      auto const& index = currentIndex ();
      if (model () && index.isValid ())
        {
          model ()->setData (index, QBrush {}, Qt::BackgroundRole);
        }
    });

  auto * defaults_action = new QAction {tr ("&Reset this item to Default 1"), this};
  addAction (defaults_action);
  connect (defaults_action, &QAction::triggered, [this] (bool /*checked*/) {
      auto const& index = currentIndex ();
      if (!model () || !index.isValid ())
        {
          return;
        }
      model ()->setData (index, model ()->data (index, DecodeHighlightingModel::EnabledDefaultRole).toBool () ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
      model ()->setData (index, model ()->data (index, DecodeHighlightingModel::ForegroundDefaultRole), Qt::ForegroundRole);
      model ()->setData (index, model ()->data (index, DecodeHighlightingModel::BackgroundDefaultRole), Qt::BackgroundRole);
    });
}

void DecodeHighlightingListView::setModel (QAbstractItemModel * next_model)
{
  if (auto * previous = model ())
    {
      disconnect (previous, nullptr, this, nullptr);
    }
  QListView::setModel (next_model);
  if (next_model)
    {
      auto const refresh_geometry = [this] { updateGeometry (); };
      connect (next_model, &QAbstractItemModel::modelReset, this, refresh_geometry);
      connect (next_model, &QAbstractItemModel::layoutChanged, this, refresh_geometry);
      connect (next_model, &QAbstractItemModel::rowsInserted, this, refresh_geometry);
      connect (next_model, &QAbstractItemModel::rowsRemoved, this, refresh_geometry);
    }
  updateGeometry ();
}

void DecodeHighlightingListView::reset ()
{
  QListView::reset ();
  updateGeometry ();
}

void DecodeHighlightingListView::refreshThemeColors ()
{
  auto const editing = !Theme::nightRendering ();
  auto const notice = editing ? QString {} : tr ("Choose another interface theme to edit saved RGB colors.");
  for (auto * action : actions ())
    if (action->property ("opensColorPicker").toBool ())
      {
        action->setEnabled (editing);
        action->setToolTip (notice);
      }
  setToolTip (notice);
  viewport ()->update ();
}

QSize DecodeHighlightingListView::sizeHint () const
{
  if (!model ()) return QListView::sizeHint ();
  auto item_height = sizeHintForRow (0);
  if (item_height >= 0)
    {
      // set the height hint to exactly the space required for all the
      // items
      return {width (), (model ()->rowCount () * (item_height + 2 * spacing ())) + 2 * frameWidth ()};
    }
  return QListView::sizeHint ();
}
