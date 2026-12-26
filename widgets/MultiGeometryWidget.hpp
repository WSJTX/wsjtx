#ifndef MULTI_GEOMETRY_WIDGET_HPP__
#define MULTI_GEOMETRY_WIDGET_HPP__

#include <cstddef>
#include <utility>
#include <array>

#include <QWidget>
#include <QByteArray>
#include <QEvent>
#include <QMoveEvent>
#include <QResizeEvent>

#include "WindowGeometryGuard.hpp"

//
// Class MultiGeometryWidget<N, Widget> - Decorate a QWidget type with
// 																				switchable geometries
//
// The abstract base class imbues a Qt Widget type with N alternative
// geometries. Sub-classes can initialise the currently selected
// geometry and the initial geometries using geometries. To switch
// geometry call select_geometry(n) which saves the current geometry
// and switches to the n'th saved geometry. A geometry carried over from
// another view is saved only after the window is moved or resized.
//
template<std::size_t N, typename Widget=QWidget>
class MultiGeometryWidget
  : public Widget
{
public:
  template<typename... Args>
  explicit MultiGeometryWidget (Args&&... args)
    : Widget {std::forward<Args> (args)...}
    , current_geometry_ {0}
  {
  }

  // A non-empty 'carried' geometry was on screen at the last save but
  // did not belong to the current view.
  void geometries (std::size_t current
                   , std::array<QByteArray, N> const& the_geometries = std::array<QByteArray, N> {}
                   , QByteArray const& carried = {})
  {
    Q_ASSERT (current < the_geometries.size ());
    desired_geometry_.clear ();
    saved_geometries_ = the_geometries;
    current_geometry_ = current;
    auto const& own = saved_geometries_[current];
    carrying_ = !carried.isEmpty () && WindowGeometryGuard::restore (*this, carried);
    if (carrying_ || WindowGeometryGuard::restore (*this, own)) return;
    carrying_ = current != 0 && WindowGeometryGuard::restore (*this, saved_geometries_[0]);
  }

  std::size_t current () const {return current_geometry_;}

  // True until the operator moves or resizes a window whose geometry
  // came from another view.
  bool carriesGeometry () const {return carrying_;}

  std::array<QByteArray, N> geometries () const
  {
    auto views = saved_geometries_;
    if (!carriesGeometry ()) views[current_geometry_] = Widget::saveGeometry ();
    return views;
  }

  // Call this to select a new geometry denoted by the 'n' argument,
  // any actual layout changes should be made in the implementation of
  // the change_layout operation below. The window keeps its geometry
  // if 'keep' is set or the new view has none saved.
  void select_geometry (std::size_t n, bool keep = false)
  {
    Q_ASSERT (n < N);
    saved_geometries_ = geometries ();
    change_layout (n);
    current_geometry_ = n;

    // Defer restoration of the window geometry until the layout
    // request event has been processed, this is necessary otherwise
    // the final geometry may be affected by widgets not shown in the
    // new layout.
    desired_geometry_ = keep ? QByteArray {} : saved_geometries_[n];
    carrying_ = desired_geometry_.isEmpty ();
  }

protected:
  virtual ~MultiGeometryWidget () {}

private:
  // Override this operation to implement any layout changes for the
  // geometry specified by the argument 'n'.
  virtual void change_layout (std::size_t n) = 0;

  bool event (QEvent * e) override
  {
    auto ret = Widget::event (e);
    if (QEvent::LayoutRequest == e->type ()
        && desired_geometry_.size ())
      {
        // Restore the new desired geometry and flag that we have done
        // so by clearing the desired_geometry_ member variable.
        QByteArray geometry;
        std::swap (geometry, desired_geometry_);
        WindowGeometryGuard::restore (*this, geometry);
      }
    return ret;
  }

  void showEvent (QShowEvent * e) override
  {
    Widget::showEvent (e);
    shown_ = true;
  }

  void moveEvent (QMoveEvent * e) override
  {
    if (shown_ && e->pos () != e->oldPos ()) carrying_ = false;
    Widget::moveEvent (e);
  }

  void resizeEvent (QResizeEvent * e) override
  {
    // Initial placement and layout minimums can resize the window without operator input.
    if (shown_ && e->size () != e->oldSize ().expandedTo (this->minimumSize ()))
      carrying_ = false;
    Widget::resizeEvent (e);
  }

  std::size_t current_geometry_;
  bool shown_ = false;
  bool carrying_ = false;
  std::array<QByteArray, N> saved_geometries_;
  QByteArray desired_geometry_;
};

#endif
