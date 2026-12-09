#include "SettingsDialogLayout.hpp"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QHeaderView>
#include <QLayout>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QSizePolicy>
#include <QString>
#include <QTableView>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#include "ui_Configuration.h"

namespace
{
  char const scroll_area_marker[] = "wsjtxSettingsPageScrollArea";
  char const wheel_forwarder_marker[] = "wsjtxSettingsWheelForwarder";

  class WheelEventForwarder final : public QObject
  {
  public:
    WheelEventForwarder (QWidget * source, QScrollArea * target)
      : QObject {source}
      , target_ {target}
    {
      source->installEventFilter (this);
    }

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (event->type () == QEvent::Wheel && target_
          && (target_->horizontalScrollBar ()->maximum ()
              > target_->horizontalScrollBar ()->minimum ()
              || target_->verticalScrollBar ()->maximum ()
                 > target_->verticalScrollBar ()->minimum ()))
        {
          event->ignore ();
          QApplication::sendEvent (target_->viewport (), event);
          return true;
        }

      return QObject::eventFilter (watched, event);
    }

  private:
    QPointer<QScrollArea> target_;
  };

  QScrollArea * findPageScrollArea (QWidget * page)
  {
    if (!page)
      {
        return nullptr;
      }

    for (auto * scroll_area : page->findChildren<QScrollArea *> (QString {}, Qt::FindDirectChildrenOnly))
      {
        if (scroll_area->property (scroll_area_marker).toBool ())
          {
            return scroll_area;
          }
      }

    return nullptr;
  }

  QScrollArea * createScrollArea (QWidget * page, QLayout * content_layout)
  {
    auto * scroll_area = new QScrollArea {page};
    scroll_area->setObjectName (page->objectName () + "_scroll_area");
    scroll_area->setProperty (scroll_area_marker, true);
    scroll_area->setFrameShape (QFrame::NoFrame);
    scroll_area->setFocusPolicy (Qt::NoFocus);
    scroll_area->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
    scroll_area->setSizeAdjustPolicy (QAbstractScrollArea::AdjustIgnored);
    scroll_area->setHorizontalScrollBarPolicy (Qt::ScrollBarAsNeeded);
    scroll_area->setVerticalScrollBarPolicy (Qt::ScrollBarAsNeeded);
    scroll_area->setWidgetResizable (true);

    // Keep the controls in the same window so Qt preserves the focus chain.
    auto * content = new QWidget {scroll_area->viewport ()};
    content->setObjectName (page->objectName () + "_scroll_content");
    content->setFocusPolicy (Qt::NoFocus);
    content->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
    content->setBackgroundRole (page->backgroundRole ());
    content->setAutoFillBackground (true);
    content->setLayout (content_layout);
    content_layout->setSizeConstraint (QLayout::SetMinAndMaxSize);
    scroll_area->setWidget (content);
    scroll_area->viewport ()->setFocusPolicy (Qt::NoFocus);
    scroll_area->viewport ()->setBackgroundRole (page->backgroundRole ());
    scroll_area->viewport ()->setAutoFillBackground (true);
    scroll_area->horizontalScrollBar ()->setFocusPolicy (Qt::NoFocus);
    scroll_area->verticalScrollBar ()->setFocusPolicy (Qt::NoFocus);

    QObject::connect (qApp, &QApplication::focusChanged, scroll_area,
                      [scroll_area, content] (QWidget *, QWidget * focused) {
                        if (focused && (focused == content || content->isAncestorOf (focused)))
                          {
                            QPointer<QWidget> target {focused};
                            QMetaObject::invokeMethod (scroll_area, [scroll_area, target] {
                                if (target && target->hasFocus ())
                                  {
                                    auto const margin = qMax (4, scroll_area->fontMetrics ().height () / 2);
                                    scroll_area->ensureWidgetVisible (target, margin, margin);
                                  }
                              }, Qt::QueuedConnection);
                          }
                      });

    return scroll_area;
  }

  QScrollArea * installPageScrollArea (QWidget * page)
  {
    if (!page)
      {
        return nullptr;
      }

    if (auto * scroll_area = findPageScrollArea (page))
      {
        return scroll_area;
      }

    auto * content_layout = page->layout ();
    if (!content_layout)
      {
        return nullptr;
      }

    auto * scroll_area = createScrollArea (page, content_layout);

    auto * page_layout = new QVBoxLayout {page};
    page_layout->setContentsMargins (0, 0, 0, 0);
    page_layout->setSpacing (0);
    page_layout->addWidget (scroll_area);

    return scroll_area;
  }

  void keepOneTableRowVisible (QTableView * table)
  {
    if (!table)
      {
        return;
      }

    auto const header_height = table->horizontalHeader ()->sizeHint ().height ();
    auto const row_height = table->fontMetrics ().height () + 4;
    table->setMinimumHeight (header_height + row_height + 2 * table->frameWidth ());
  }

  void forwardWheelEvents (QWidget * source, QScrollArea * target)
  {
    if (!source || !target || source->property (wheel_forwarder_marker).toBool ())
      {
        return;
      }

    source->setProperty (wheel_forwarder_marker, true);
    new WheelEventForwarder {source, target};
  }
}

void SettingsDialogLayout::install (Ui::configuration_dialog const& ui)
{
  for (auto * page : {
       ui.general_tab,
       ui.radio_tab,
       ui.audio_tab,
       ui.reporting_tab,
       ui.colors_tab,
       ui.advanced_tab,
       ui.alerts_tab,
       ui.filters_tab,
       })
    {
      installPageScrollArea (page);
    }

  keepOneTableRowVisible (ui.frequencies_table_view);
  keepOneTableRowVisible (ui.stations_table_view);
  forwardWheelEvents (ui.highlighting_list_view->viewport (),
                      findPageScrollArea (ui.colors_tab));
  ui.configuration_tabs->tabBar ()->setUsesScrollButtons (true);
}

QScrollArea * SettingsDialogLayout::pageScrollArea (QWidget * page)
{
  return findPageScrollArea (page);
}

QSize SettingsDialogLayout::preferredWindowSize (QDialog& dialog,
                                                 Ui::configuration_dialog const& ui)
{
  dialog.ensurePolished ();
  dialog.layout ()->activate ();
  auto required_size = dialog.sizeHint ();
  auto * selected_page = ui.configuration_tabs->currentWidget ();
  struct PageGeometry
  {
    QScrollArea * scrollArea;
    QSize chromeSize;
  };
  QVector<PageGeometry> page_geometries;

  for (auto * page : {
       ui.general_tab,
       ui.radio_tab,
       ui.audio_tab,
       ui.reporting_tab,
       ui.colors_tab,
       ui.advanced_tab,
       ui.alerts_tab,
       ui.filters_tab,
       })
    {
      ui.configuration_tabs->setCurrentWidget (page);
      dialog.layout ()->activate ();
      auto * scroll_area = findPageScrollArea (page);
      auto const chrome_size = dialog.size () - scroll_area->viewport ()->size ();
      auto const page_size = scroll_area->widget ()->minimumSizeHint () + chrome_size;
      required_size.setWidth (qMax (required_size.width (),
                                    page_size.width ()
                                    + scroll_area->verticalScrollBar ()->sizeHint ().width ()));
      page_geometries.push_back ({scroll_area, chrome_size});
    }

  int tallest_page = 0;
  int next_tallest_page = 0;
  for (auto const& page : page_geometries)
    {
      auto * content = page.scrollArea->widget ();
      auto const minimum_size = content->minimumSizeHint ();
      auto const content_width = qMax (minimum_size.width (), required_size.width ()
        - page.chromeSize.width () - page.scrollArea->verticalScrollBar ()->sizeHint ().width ());
      auto const page_height = qMax (minimum_size.height (), content->hasHeightForWidth ()
        ? content->heightForWidth (content_width) : minimum_size.height ()) + page.chromeSize.height ();
      if (page_height > tallest_page)
        {
          next_tallest_page = tallest_page;
          tallest_page = page_height;
        }
      else
        {
          next_tallest_page = qMax (next_tallest_page, page_height);
        }
    }

  ui.configuration_tabs->setCurrentWidget (selected_page);
  // The tallest page can scroll without making every other tab waste that height.
  required_size.setHeight (qMax (required_size.height (), next_tallest_page));
  return required_size;
}

QSize SettingsDialogLayout::boundedWindowSize (QSize requested, QSize available,
                                               QMargins frame_margins)
{
  available.rwidth () -= frame_margins.left () + frame_margins.right ();
  available.rheight () -= frame_margins.top () + frame_margins.bottom ();
  available.setWidth (qMax (1, available.width ()));
  available.setHeight (qMax (1, available.height ()));
  return requested.boundedTo (available);
}

QPoint SettingsDialogLayout::boundedFramePosition (QRect frame, QRect available)
{
  return {
    qBound (available.left (), frame.left (), qMax (available.left (), available.right () - frame.width () + 1)),
    qBound (available.top (), frame.top (), qMax (available.top (), available.bottom () - frame.height () + 1)),
  };
}
