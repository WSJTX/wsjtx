#include <QApplication>
#include <QDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGroupBox>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QStringList>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTest>
#include <QWheelEvent>
#include <QWindow>

#include "models/DecodeHighlightingModel.hpp"
#include "widgets/SettingsDialogLayout.hpp"
#include "widgets/Theme.hpp"

#include "ui_Configuration.h"

namespace
{
  struct DialogFixture
  {
    explicit DialogFixture (int font_delta = 0)
    {
      if (font_delta)
        {
          auto font = dialog.font ();
          font.setPointSize (font.pointSize () + font_delta);
          dialog.setFont (font);
        }

      ui.setupUi (&dialog);
      highlighting_model.set_font (dialog.font ());
      ui.highlighting_list_view->setModel (&highlighting_model);
      SettingsDialogLayout::install (ui);
    }

    QDialog dialog;
    Ui::configuration_dialog ui;
    DecodeHighlightingModel highlighting_model;
  };

  QList<QWidget *> scrollablePages (Ui::configuration_dialog const& ui)
  {
    return {
      ui.general_tab,
      ui.radio_tab,
      ui.audio_tab,
      ui.reporting_tab,
      ui.colors_tab,
      ui.advanced_tab,
      ui.alerts_tab,
      ui.filters_tab,
    };
  }

  QList<QWidget *> allPages (Ui::configuration_dialog const& ui)
  {
    return {
      ui.general_tab,
      ui.radio_tab,
      ui.audio_tab,
      ui.tx_macros_tab,
      ui.reporting_tab,
      ui.frequencies_tab,
      ui.colors_tab,
      ui.advanced_tab,
      ui.alerts_tab,
      ui.filters_tab,
    };
  }

  void settleLayouts ()
  {
    QCoreApplication::sendPostedEvents ();
    QApplication::processEvents ();
  }

  void showDialog (QDialog& dialog, QSize size)
  {
    dialog.ensurePolished ();
    dialog.layout ()->activate ();
    dialog.resize (size);
    dialog.show ();
    settleLayouts ();
  }

  QRect geometryIn (QWidget const * widget, QWidget const * ancestor)
  {
    return {widget->mapTo (ancestor, QPoint {}), widget->size ()};
  }

  bool isFullyInside (QWidget const * widget, QWidget const * ancestor)
  {
    return ancestor->contentsRect ().contains (geometryIn (widget, ancestor));
  }

  bool isFullyVisible (QWidget const * widget, QScrollArea const * scroll_area)
  {
    return scroll_area->viewport ()->rect ().contains (
      geometryIn (widget, scroll_area->viewport ()));
  }

  QString sizeText (QSize size)
  {
    return QString {"%1x%2"}.arg (size.width ()).arg (size.height ());
  }

  QString scrollDiagnostics (QWidget const * page, QDialog const& dialog,
                             QScrollArea const * scroll_area)
  {
    auto const * content = scroll_area->widget ();
    return QString {"%1 style=%2 font=%3/%4pt dialog=%5 viewport=%6 "
                    "content=%7 contentHint=%8 contentMinimumHint=%9 ranges=%10x%11"}
      .arg (page->objectName (), qApp->style ()->objectName (), dialog.font ().family ())
      .arg (dialog.font ().pointSizeF ())
      .arg (sizeText (dialog.size ()), sizeText (scroll_area->viewport ()->size ()),
            sizeText (content->size ()), sizeText (content->sizeHint ()),
            sizeText (content->minimumSizeHint ()))
      .arg (scroll_area->horizontalScrollBar ()->maximum ())
      .arg (scroll_area->verticalScrollBar ()->maximum ());
  }

  void sendWheelEvent (QWidget * target, QPoint angle_delta)
  {
    auto const local_position = QPointF {target->rect ().center ()};
    auto const global_position = QPointF {target->mapToGlobal (local_position.toPoint ())};
    QWheelEvent event {local_position, global_position, {}, angle_delta,
                       Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false};
    QApplication::sendEvent (target, &event);
    settleLayouts ();
  }
}

class TestConfigurationDialogLayout final
  : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void pagesRetainIdentityAndScrollingPolicy ();
  void wrappingPagesPreservesTabOrder ();
  void interfaceSelectorsHaveLabelsAndRemainReachable_data ();
  void interfaceSelectorsHaveLabelsAndRemainReachable ();
  void windowSizeIsBoundedByAvailableGeometry ();
  void framePositionIsBoundedByAvailableGeometry ();
  void networkLoginControlsRemainReachable_data ();
  void networkLoginControlsRemainReachable ();
  void compactControlsKeepNaturalGeometry_data ();
  void compactControlsKeepNaturalGeometry ();
  void constrainedDialogKeepsNavigationAndActionsReachable_data ();
  void constrainedDialogKeepsNavigationAndActionsReachable ();
  void preferredDialogSizeKeepsPagesUsable_data ();
  void preferredDialogSizeKeepsPagesUsable ();
  void keyboardFocusRevealsOffscreenControls ();
  void queuedRevealIgnoresUnfocusedControl ();
  void wheelEventsScrollThePage ();
  void colorsPageOwnsVerticalScrolling ();
  void audioPathsFollowInterfaceTheme ();
  void menuActionButtonsReservePopupIndicatorSpace ();
};

void TestConfigurationDialogLayout::interfaceSelectorsHaveLabelsAndRemainReachable_data ()
{
  QTest::addColumn<QSize> ("dialog_size");
  QTest::newRow ("default-size") << QSize {700, 650};
  QTest::newRow ("constrained-size") << QSize {683, 439};
}

void TestConfigurationDialogLayout::interfaceSelectorsHaveLabelsAndRemainReachable ()
{
  QFETCH (QSize, dialog_size);
  DialogFixture fixture;
  auto& ui = fixture.ui;
  QCOMPARE (ui.interface_theme_label->buddy (), ui.interface_theme_combo_box);
  QVERIFY (!ui.interface_theme_combo_box->accessibleName ().isEmpty ());
  QVERIFY (!ui.interface_theme_combo_box->accessibleDescription ().isEmpty ());
  QCOMPARE (ui.language_label->buddy (), ui.language_combo_box);
  QVERIFY (!ui.language_combo_box->accessibleName ().isEmpty ());
  QVERIFY (!ui.language_combo_box->accessibleDescription ().isEmpty ());
  ui.language_combo_box->addItem (QStringLiteral ("System default"));
  ui.interface_theme_combo_box->addItem (QStringLiteral ("Dark (red-green friendly)"));
  ui.configuration_tabs->setCurrentWidget (ui.general_tab);
  showDialog (fixture.dialog, dialog_size);
  auto * scroll_area = SettingsDialogLayout::pageScrollArea (ui.general_tab);
  auto const reveal = [&] (QWidget * control) {
    scroll_area->ensureWidgetVisible (control);
    settleLayouts ();
    return isFullyVisible (control, scroll_area);
  };
  QTRY_VERIFY (reveal (ui.interface_theme_combo_box));
  auto const selector_width = ui.language_combo_box->sizeHint ().width ();
  auto const content_minimum_width = scroll_area->widget ()->minimumSizeHint ().width ();
  ui.language_combo_box->addItem (QString (60, QChar {'W'}));
  ui.language_combo_box->setCurrentIndex (ui.language_combo_box->count () - 1);
  settleLayouts ();
  QTRY_VERIFY2 (reveal (ui.language_combo_box),
            qPrintable (scrollDiagnostics (ui.general_tab, fixture.dialog, scroll_area)
                        + QString {" control=%1,%2 %3x%4"}
                          .arg (geometryIn (ui.language_combo_box, scroll_area->viewport ()).x ())
                          .arg (geometryIn (ui.language_combo_box, scroll_area->viewport ()).y ())
                          .arg (ui.language_combo_box->width ()).arg (ui.language_combo_box->height ())));
  QCOMPARE (ui.language_combo_box->sizeHint ().width (), selector_width);
  QCOMPARE (scroll_area->widget ()->minimumSizeHint ().width (), content_minimum_width);
}

void TestConfigurationDialogLayout::pagesRetainIdentityAndScrollingPolicy ()
{
  DialogFixture fixture;
  auto& ui = fixture.ui;

  auto const pages = allPages (ui);
  QStringList const page_names {
    "general_tab",
    "radio_tab",
    "audio_tab",
    "tx_macros_tab",
    "reporting_tab",
    "frequencies_tab",
    "colors_tab",
    "advanced_tab",
    "alerts_tab",
    "filters_tab",
  };

  QCOMPARE (ui.configuration_tabs->count (), page_names.size ());
  for (int index = 0; index < pages.size (); ++index)
    {
      QCOMPARE (ui.configuration_tabs->widget (index), pages.at (index));
      QCOMPARE (pages.at (index)->objectName (), page_names.at (index));
      QVERIFY (!ui.configuration_tabs->tabText (index).isEmpty ());
    }

  SettingsDialogLayout::install (ui);
  for (auto * page : scrollablePages (ui))
    {
      auto * scroll_area = SettingsDialogLayout::pageScrollArea (page);
      QVERIFY (scroll_area);
      QCOMPARE (scroll_area->parentWidget (), page);
      QCOMPARE (scroll_area->objectName (), page->objectName () + "_scroll_area");
      QCOMPARE (scroll_area->focusPolicy (), Qt::NoFocus);
      QCOMPARE (scroll_area->viewport ()->focusPolicy (), Qt::NoFocus);
      QCOMPARE (scroll_area->horizontalScrollBar ()->focusPolicy (), Qt::NoFocus);
      QCOMPARE (scroll_area->verticalScrollBar ()->focusPolicy (), Qt::NoFocus);
      QCOMPARE (scroll_area->frameShape (), QFrame::NoFrame);
      QCOMPARE (scroll_area->horizontalScrollBarPolicy (), Qt::ScrollBarAsNeeded);
      QCOMPARE (scroll_area->verticalScrollBarPolicy (), Qt::ScrollBarAsNeeded);
      QVERIFY (scroll_area->widgetResizable ());
      QVERIFY (scroll_area->widget ());
      QCOMPARE (scroll_area->widget ()->focusPolicy (), Qt::NoFocus);
      QCOMPARE (page->findChildren<QScrollArea *> (QString {}, Qt::FindDirectChildrenOnly).size (), 1);
      QVERIFY (scroll_area->widget ()->findChildren<QScrollArea *>().isEmpty ());
    }

  auto * general_scroll_area = SettingsDialogLayout::pageScrollArea (ui.general_tab);
  QVERIFY (general_scroll_area->widget ()->isAncestorOf (ui.callsign_line_edit));
  QCOMPARE (ui.callsign_label->buddy (), ui.callsign_line_edit);
  auto * colors_scroll_area = SettingsDialogLayout::pageScrollArea (ui.colors_tab);
  QVERIFY (colors_scroll_area->widget ()->isAncestorOf (ui.highlighting_list_view));
  QCOMPARE (ui.highlighting_list_view->verticalScrollBarPolicy (), Qt::ScrollBarAlwaysOff);
  QCOMPARE (SettingsDialogLayout::pageScrollArea (ui.tx_macros_tab), nullptr);
  QCOMPARE (SettingsDialogLayout::pageScrollArea (ui.frequencies_tab), nullptr);
  QVERIFY (ui.configuration_tabs->tabBar ()->usesScrollButtons ());
}

void TestConfigurationDialogLayout::wrappingPagesPreservesTabOrder ()
{
  QDialog dialog;
  Ui::configuration_dialog ui;
  ui.setupUi (&dialog);

  auto const tab_stops = [&dialog] {
    QList<QWidget *> result;
    for (auto * widget = dialog.nextInFocusChain (); widget != &dialog;
         widget = widget->nextInFocusChain ())
      {
        if (widget->focusPolicy () & Qt::TabFocus)
          {
            result.append (widget);
          }
      }
    return result;
  };

  auto const expected = tab_stops ();
  QVERIFY (expected.contains (ui.callsign_line_edit));
  QVERIFY (expected.contains (ui.configuration_dialog_button_box->button (QDialogButtonBox::Ok)));
  SettingsDialogLayout::install (ui);
  QCOMPARE (tab_stops (), expected);
}

void TestConfigurationDialogLayout::windowSizeIsBoundedByAvailableGeometry ()
{
  QMargins const frame_margins {10, 20, 10, 20};
  QSize const available {1200, 900};

  QCOMPARE (SettingsDialogLayout::boundedWindowSize ({800, 600}, available, frame_margins),
            QSize (800, 600));
  QCOMPARE (SettingsDialogLayout::boundedWindowSize ({1400, 1000}, available, frame_margins),
            QSize (1180, 860));
  QCOMPARE (SettingsDialogLayout::boundedWindowSize ({1400, 500}, available, frame_margins),
            QSize (1180, 500));
  QCOMPARE (SettingsDialogLayout::boundedWindowSize ({100, 100}, {10, 10}, frame_margins),
            QSize (1, 1));
}

void TestConfigurationDialogLayout::framePositionIsBoundedByAvailableGeometry ()
{
  QRect const available {-1200, 30, 1200, 870};
  QCOMPARE (SettingsDialogLayout::boundedFramePosition ({-1100, 60, 800, 700}, available),
            QPoint (-1100, 60));
  QCOMPARE (SettingsDialogLayout::boundedFramePosition ({-700, 290, 800, 700}, available),
            QPoint (-800, 200));
  QCOMPARE (SettingsDialogLayout::boundedFramePosition ({-1250, 0, 800, 700}, available),
            available.topLeft ());
  QCOMPARE (SettingsDialogLayout::boundedFramePosition ({-900, 200, 1250, 900}, available),
            available.topLeft ());
}

void TestConfigurationDialogLayout::networkLoginControlsRemainReachable_data ()
{
  QTest::addColumn<int> ("font_delta");
  QTest::addColumn<QSize> ("dialog_size");
  for (auto font_delta : {0, 4})
    {
      QTest::newRow (qPrintable (QString {"preferred-font-%1"}.arg (font_delta)))
        << font_delta << QSize {700, 650};
      QTest::newRow (qPrintable (QString {"constrained-font-%1"}.arg (font_delta)))
        << font_delta << QSize {683, 439};
    }
}

void TestConfigurationDialogLayout::networkLoginControlsRemainReachable ()
{
  QFETCH (int, font_delta);
  QFETCH (QSize, dialog_size);
  DialogFixture fixture {font_delta};
  auto& ui = fixture.ui;
  auto& dialog = fixture.dialog;
  ui.configuration_tabs->setCurrentWidget (ui.radio_tab);
  ui.network_credentials_group_box->setVisible (true);
  showDialog (dialog, dialog_size);
  auto * scroll_area = SettingsDialogLayout::pageScrollArea (ui.radio_tab);
  QVERIFY (scroll_area);
  QVERIFY (isFullyInside (ui.network_credentials_group_box, ui.CAT_control_group_box));
  QCOMPARE (ui.network_username_label->buddy (), ui.network_username_line_edit);
  QCOMPARE (ui.network_password_label->buddy (), ui.network_password_line_edit);
  QCOMPARE (ui.network_password_line_edit->echoMode (), QLineEdit::Password);
  QVERIFY (!ui.remember_network_password_check_box->isChecked ());
  for (auto * control : QList<QWidget *> {ui.network_username_line_edit,
                                          ui.network_password_line_edit,
                                          ui.remember_network_password_check_box})
    {
      QVERIFY (!control->accessibleName ().isEmpty ());
      QVERIFY (isFullyInside (control, ui.network_credentials_group_box));
      auto const reveal_control = [&] {
        auto const bounds = geometryIn (control, scroll_area->widget ());
        scroll_area->ensureVisible (bounds.center ().x (), bounds.center ().y (),
                                   bounds.width () / 2 + 1, bounds.height () / 2 + 1);
        settleLayouts ();
        return isFullyVisible (control, scroll_area);
      };
      QTRY_VERIFY2 (reveal_control (), qPrintable (
        control->objectName () + ' ' + scrollDiagnostics (ui.radio_tab, dialog, scroll_area)));
    }
}

void TestConfigurationDialogLayout::compactControlsKeepNaturalGeometry_data ()
{
  QTest::addColumn<int> ("font_delta");
  QTest::newRow ("default-font") << 0;
  QTest::newRow ("larger-accessibility-font") << 4;
}

void TestConfigurationDialogLayout::compactControlsKeepNaturalGeometry ()
{
  QFETCH (int, font_delta);

  QWidget host;
  DialogFixture fixture {font_delta};
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  dialog.setParent (&host, Qt::Widget);
  host.show ();
  showDialog (dialog, {640, 480});

  ui.configuration_tabs->setCurrentWidget (ui.general_tab);
  settleLayouts ();
  QVERIFY (qAbs (ui.grid_line_edit->geometry ().center ().y ()
                 - ui.use_dynamic_grid->geometry ().center ().y ()) <= 2);

  ui.hamlib_audio_rx_group_box->setVisible (true);
  ui.configuration_tabs->setCurrentWidget (ui.audio_tab);
  settleLayouts ();
  auto * attenuation = ui.hamlib_audio_rx_attenuation_spin_box;
  auto * attenuation_label = ui.hamlib_audio_rx_attenuation_label;
  QVERIFY (attenuation->isVisibleTo (&dialog));
  QVERIFY (attenuation_label->isVisibleTo (&dialog));
  QVERIFY (isFullyInside (attenuation, ui.hamlib_audio_rx_group_box));
  QVERIFY (isFullyInside (attenuation_label, ui.hamlib_audio_rx_group_box));
  QCOMPARE (attenuation_label->buddy (), attenuation);
  QCOMPARE (attenuation_label->text ().remove ('&'), QString {"Input attenuation:"});
  QCOMPARE (attenuation->minimum (), 0);
  QCOMPARE (attenuation->maximum (), 90);
  QCOMPARE (attenuation->value (), 0);
  QVERIFY (!attenuation->accessibleName ().isEmpty ());
  QVERIFY (!attenuation->accessibleDescription ().isEmpty ());
  QVERIFY (isFullyInside (ui.hamlib_audio_rx_check_box, ui.hamlib_audio_rx_group_box));
  QVERIFY (isFullyInside (ui.hamlib_audio_tx_check_box, ui.hamlib_audio_rx_group_box));
  auto * audio_scroll_area = SettingsDialogLayout::pageScrollArea (ui.audio_tab);
  QVERIFY (audio_scroll_area);
  QVERIFY (isFullyInside (ui.hamlib_audio_rx_group_box, audio_scroll_area->widget ()));
  // The offscreen fallback font can make a single checkbox wider than the viewport.
  auto const checkbox_width = qMax (ui.hamlib_audio_rx_check_box->sizeHint ().width (),
                                    ui.hamlib_audio_tx_check_box->sizeHint ().width ());
  auto const compact_size = dialog.size ();
  auto const extra_width = checkbox_width + 2 - audio_scroll_area->viewport ()->width ();
  if (extra_width > 0)
    {
      dialog.resize (dialog.width () + extra_width, dialog.height ());
      settleLayouts ();
    }
  for (auto * control : QList<QWidget *> {ui.hamlib_audio_rx_check_box, ui.hamlib_audio_tx_check_box,
                            ui.hamlib_audio_rx_attenuation_spin_box})
    {
      auto const reveal_control = [&] {
        auto const bounds = geometryIn (control, audio_scroll_area->widget ());
        audio_scroll_area->ensureVisible (bounds.center ().x (), bounds.center ().y (),
                                         bounds.width () / 2 + 1, bounds.height () / 2 + 1);
        settleLayouts ();
        return isFullyVisible (control, audio_scroll_area);
      };
      QTRY_VERIFY2 (reveal_control (), qPrintable (
        control->objectName () + ' ' + scrollDiagnostics (ui.audio_tab, dialog, audio_scroll_area)
          + QString {" control=%1,%2 %3x%4"}
            .arg (geometryIn (control, audio_scroll_area->viewport ()).x ())
            .arg (geometryIn (control, audio_scroll_area->viewport ()).y ())
            .arg (control->width ()).arg (control->height ())));
    }

  dialog.resize (compact_size);
  ui.configuration_tabs->setCurrentWidget (ui.advanced_tab);
  settleLayouts ();
  for (auto * label : {ui.best_sp_explanation_label, ui.best_sp_matching_explanation_label})
    {
      QVERIFY (isFullyInside (label, ui.best_sp_group_box));
      QVERIFY2 (label->height () >= label->heightForWidth (label->width ()),
                qPrintable (label->objectName () + " clips its wrapped explanation"));
    }
  for (auto const& group_and_controls : {
         qMakePair (ui.groupBox_10,
                    QList<QWidget *> {ui.cbx2ToneSpacing, ui.cbx4ToneSpacing}),
         qMakePair (ui.groupBox_7,
                    QList<QWidget *> {ui.rbLowSidelobes, ui.rbMaxSensitivity}),
       })
    {
      auto * group = group_and_controls.first;
      QCOMPARE (group->sizePolicy ().verticalPolicy (), QSizePolicy::Minimum);
      QVERIFY (group->height () >= group->sizeHint ().height ());
      for (auto * control : group_and_controls.second)
        {
          QVERIFY (isFullyInside (control, group));
        }
    }

  ui.configuration_tabs->setCurrentWidget (ui.colors_tab);
  for (int width : {420, 640, 1100})
    {
      dialog.resize (width, 480);
      settleLayouts ();
      QCOMPARE (dialog.width (), width);
      auto * up = ui.move_highlighting_up_push_button;
      auto * down = ui.move_highlighting_down_push_button;
      for (auto * button : {up, down})
        {
          QVERIFY (button->width () >= button->minimumSizeHint ().width ());
          QVERIFY2 (button->width () <= button->sizeHint ().width () + 2,
                    qPrintable (QString {"%1 dialogWidth=%2 actual=%3 hint=%4"}
                      .arg (button->objectName ()).arg (width)
                      .arg (sizeText (button->size ()), sizeText (button->sizeHint ()))));
          QVERIFY (isFullyInside (button, ui.groupBox_12));
        }
      QVERIFY (qAbs (up->geometry ().center ().y ()
                     - down->geometry ().center ().y ()) <= 2);
      QVERIFY (ui.highlighting_actions_tool_button->geometry ().right ()
               < up->geometry ().left ());
      QVERIFY (up->geometry ().right () < down->geometry ().left ());
    }
}

void TestConfigurationDialogLayout::constrainedDialogKeepsNavigationAndActionsReachable_data ()
{
  QTest::addColumn<int> ("font_delta");
  QTest::newRow ("default-font") << 0;
  QTest::newRow ("larger-accessibility-font") << 4;
}

void TestConfigurationDialogLayout::constrainedDialogKeepsNavigationAndActionsReachable ()
{
  QFETCH (int, font_delta);

  QWidget host;
  DialogFixture fixture {font_delta};
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  dialog.setParent (&host, Qt::Widget);
  host.show ();
  QSize const constrained_size {640, 480};
  showDialog (dialog, constrained_size);

  QCOMPARE (dialog.size (), constrained_size);
  QVERIFY (ui.configuration_tabs->isVisibleTo (&dialog));
  QVERIFY (isFullyInside (ui.configuration_tabs, &dialog));
  QVERIFY (ui.configuration_dialog_button_box->isVisibleTo (&dialog));
  QVERIFY (isFullyInside (ui.configuration_dialog_button_box, &dialog));

  auto * ok = ui.configuration_dialog_button_box->button (QDialogButtonBox::Ok);
  auto * cancel = ui.configuration_dialog_button_box->button (QDialogButtonBox::Cancel);
  QVERIFY (ok);
  QVERIFY (cancel);
  auto const button_box_geometry = geometryIn (ui.configuration_dialog_button_box, &dialog);

  for (int index = 0; index < ui.configuration_tabs->count (); ++index)
    {
      ui.configuration_tabs->setCurrentIndex (index);
      settleLayouts ();

      QCOMPARE (ui.configuration_tabs->currentWidget (), allPages (ui).at (index));
      QVERIFY (ui.configuration_tabs->currentWidget ()->isVisibleTo (&dialog));
      QVERIFY (ui.configuration_tabs->tabBar ()->rect ().intersects (
        ui.configuration_tabs->tabBar ()->tabRect (index)));
      QVERIFY (isFullyInside (ui.configuration_dialog_button_box, &dialog));
      QCOMPARE (geometryIn (ui.configuration_dialog_button_box, &dialog), button_box_geometry);
      QVERIFY (ok->isVisibleTo (&dialog));
      QVERIFY (cancel->isVisibleTo (&dialog));
      QVERIFY (isFullyInside (ok, &dialog));
      QVERIFY (isFullyInside (cancel, &dialog));

      if (auto * scroll_area = SettingsDialogLayout::pageScrollArea (
            ui.configuration_tabs->currentWidget ()))
        {
          auto const minimum_hint = scroll_area->widget ()->minimumSizeHint ();
          auto const message = scrollDiagnostics (ui.configuration_tabs->currentWidget (),
                                                  dialog, scroll_area);
          QVERIFY2 (scroll_area->widget ()->width () >= minimum_hint.width (),
                    qPrintable (message));
          QVERIFY2 (scroll_area->widget ()->height () >= minimum_hint.height (),
                    qPrintable (message));
        }
    }

  ui.configuration_tabs->setCurrentWidget (ui.frequencies_tab);
  settleLayouts ();
  for (auto * table : {ui.frequencies_table_view, ui.stations_table_view})
    {
      QVERIFY (table->height () >= table->minimumHeight ());
      QVERIFY (table->viewport ()->height () >= table->fontMetrics ().height ());
      QVERIFY (isFullyInside (table, ui.frequencies_tab));
    }

  ui.configuration_tabs->setCurrentWidget (ui.advanced_tab);
  settleLayouts ();
  auto * advanced_scroll_area = SettingsDialogLayout::pageScrollArea (ui.advanced_tab);
  QVERIFY (advanced_scroll_area->verticalScrollBar ()->maximum () > 0);
  advanced_scroll_area->verticalScrollBar ()->setValue (
    advanced_scroll_area->verticalScrollBar ()->maximum ());
  advanced_scroll_area->horizontalScrollBar ()->setValue (
    advanced_scroll_area->horizontalScrollBar ()->maximum ());
  settleLayouts ();
  QCOMPARE (geometryIn (ui.configuration_dialog_button_box, &dialog), button_box_geometry);

  dialog.resize ({420, 480});
  settleLayouts ();
  QVERIFY (ui.configuration_tabs->tabBar ()->width ()
           < ui.configuration_tabs->tabBar ()->sizeHint ().width ());
  for (int index = 0; index < ui.configuration_tabs->count (); ++index)
    {
      ui.configuration_tabs->setCurrentIndex (index);
      settleLayouts ();
      QVERIFY (ui.configuration_tabs->tabBar ()->rect ().intersects (
        ui.configuration_tabs->tabBar ()->tabRect (index)));
      QVERIFY (isFullyInside (ui.configuration_dialog_button_box, &dialog));
    }
}

void TestConfigurationDialogLayout::preferredDialogSizeKeepsPagesUsable_data ()
{
  QTest::addColumn<int> ("font_delta");
  QTest::newRow ("default-font") << 0;
  QTest::newRow ("larger-accessibility-font") << 4;
}

void TestConfigurationDialogLayout::preferredDialogSizeKeepsPagesUsable ()
{
  QFETCH (int, font_delta);

  QWidget host;
  DialogFixture fixture {font_delta};
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  dialog.setParent (&host, Qt::Widget);
  host.show ();
  showDialog (dialog, {827, 705});
  auto const preferred_size = SettingsDialogLayout::preferredWindowSize (dialog, ui);
  QVERIFY (preferred_size.width () >= dialog.sizeHint ().width ());
  QVERIFY (preferred_size.height () >= dialog.sizeHint ().height ());
  showDialog (dialog, preferred_size);

  int vertically_scrolling_pages = 0;
  for (auto * page : scrollablePages (ui))
    {
      ui.configuration_tabs->setCurrentWidget (page);
      settleLayouts ();
      auto * scroll_area = SettingsDialogLayout::pageScrollArea (page);
      auto const message = scrollDiagnostics (page, dialog, scroll_area);
      QVERIFY2 (scroll_area->horizontalScrollBar ()->maximum () == 0,
                qPrintable (message));
      if (scroll_area->verticalScrollBar ()->maximum () > 0)
        {
          ++vertically_scrolling_pages;
        }
    }
  QVERIFY (vertically_scrolling_pages <= 1);

  ui.configuration_tabs->setCurrentWidget (ui.general_tab);
  settleLayouts ();
  QVERIFY (ui.station_group_box->height () <= ui.station_group_box->sizeHint ().height () + 2);

  dialog.resize (preferred_size.width (), qMax (480, preferred_size.height () - 200));
  settleLayouts ();
  for (auto * page : scrollablePages (ui))
    {
      ui.configuration_tabs->setCurrentWidget (page);
      settleLayouts ();
      auto * scroll_area = SettingsDialogLayout::pageScrollArea (page);
      auto const message = scrollDiagnostics (page, dialog, scroll_area);
      QVERIFY2 (scroll_area->horizontalScrollBar ()->maximum () == 0,
                qPrintable (message));
    }
}

void TestConfigurationDialogLayout::keyboardFocusRevealsOffscreenControls ()
{
  DialogFixture fixture;
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  auto const focus_diagnostics = [&] (QWidget const * target) {
    auto const name = [] (QWidget const * widget) {
      return widget ? QString {"%1:%2"}.arg (widget->metaObject ()->className (), widget->objectName ())
                    : QStringLiteral ("none");
    };
    return QString {"page=%1 activeWindow=%2 dialogActive=%3 exposed=%4 target=%5 "
                    "visible=%6 enabled=%7 focusPolicy=%8 focusProxy=%9 focusWidget=%10"}
      .arg (ui.configuration_tabs->currentWidget ()->objectName (), name (QApplication::activeWindow ()))
      .arg (dialog.isActiveWindow ())
      .arg (dialog.windowHandle () && dialog.windowHandle ()->isExposed ())
      .arg (name (target)).arg (target->isVisible ()).arg (target->isEnabled ())
      .arg (int (target->focusPolicy ())).arg (name (target->focusProxy ()), name (QApplication::focusWidget ()));
  };
  auto const prepare_focus = [&] (QWidget const * target) {
    dialog.raise ();
    dialog.activateWindow ();
    return QTest::qWaitFor ([&] {
      return dialog.isActiveWindow () && target->isVisible () && target->isEnabled ();
    }, 10000);
  };
  ui.configuration_tabs->setCurrentWidget (ui.advanced_tab);
  showDialog (dialog, {620, 360});

  auto * advanced_scroll_area = SettingsDialogLayout::pageScrollArea (ui.advanced_tab);
  auto * vertical_scroll_bar = advanced_scroll_area->verticalScrollBar ();
  QVERIFY (vertical_scroll_bar->maximum () > 0);
  vertical_scroll_bar->setValue (vertical_scroll_bar->minimum ());
  advanced_scroll_area->horizontalScrollBar ()->setValue (
    advanced_scroll_area->horizontalScrollBar ()->minimum ());
  settleLayouts ();

  QVERIFY (!isFullyVisible (ui.pbTestCloudlog, advanced_scroll_area));
  auto const button_box_geometry = geometryIn (ui.configuration_dialog_button_box, &dialog);
  QVERIFY2 (prepare_focus (ui.pbTestCloudlog), qPrintable (focus_diagnostics (ui.pbTestCloudlog)));
  ui.pbTestCloudlog->setFocus (Qt::TabFocusReason);

  QTRY_VERIFY2_WITH_TIMEOUT (QApplication::focusWidget () == ui.pbTestCloudlog,
                            qPrintable (focus_diagnostics (ui.pbTestCloudlog)), 10000);
  QTRY_VERIFY (vertical_scroll_bar->value () > vertical_scroll_bar->minimum ());
  QTRY_VERIFY (isFullyVisible (ui.pbTestCloudlog, advanced_scroll_area));
  QCOMPARE (geometryIn (ui.configuration_dialog_button_box, &dialog), button_box_geometry);

  ui.configuration_tabs->setCurrentWidget (ui.filters_tab);
  dialog.resize ({420, 480});
  // Leave the first column offscreen at maximum scroll even with narrow fonts.
  ui.Territory4->setMinimumWidth (dialog.width ());
  settleLayouts ();
  auto * filters_scroll_area = SettingsDialogLayout::pageScrollArea (ui.filters_tab);
  auto * horizontal_scroll_bar = filters_scroll_area->horizontalScrollBar ();
  QVERIFY (horizontal_scroll_bar->maximum () > 0);
  auto * ok = ui.configuration_dialog_button_box->button (QDialogButtonBox::Ok);
  QVERIFY2 (prepare_focus (ok), qPrintable (focus_diagnostics (ok)));
  ok->setFocus (Qt::TabFocusReason);
  QTRY_VERIFY2_WITH_TIMEOUT (QApplication::focusWidget () == ok,
                            qPrintable (focus_diagnostics (ok)), 10000);
  horizontal_scroll_bar->setValue (horizontal_scroll_bar->maximum ());
  filters_scroll_area->verticalScrollBar ()->setValue (
    filters_scroll_area->verticalScrollBar ()->minimum ());
  settleLayouts ();
  auto const filters_button_box_geometry = geometryIn (
    ui.configuration_dialog_button_box, &dialog);

  auto * left_side_control = ui.Territory1;
  auto const initial_horizontal_position = horizontal_scroll_bar->value ();
  QVERIFY (!isFullyVisible (left_side_control, filters_scroll_area));
  QVERIFY2 (prepare_focus (left_side_control), qPrintable (focus_diagnostics (left_side_control)));
  left_side_control->setFocus (Qt::TabFocusReason);
  QTRY_VERIFY2_WITH_TIMEOUT (QApplication::focusWidget () == left_side_control,
                            qPrintable (focus_diagnostics (left_side_control)), 10000);
  QTRY_VERIFY (horizontal_scroll_bar->value () < initial_horizontal_position);
  QTRY_VERIFY (isFullyVisible (left_side_control, filters_scroll_area));
  QCOMPARE (geometryIn (ui.configuration_dialog_button_box, &dialog),
            filters_button_box_geometry);

  ui.configuration_tabs->setCurrentWidget (ui.colors_tab);
  settleLayouts ();
  auto * colors_scroll_area = SettingsDialogLayout::pageScrollArea (ui.colors_tab);
  QVERIFY2 (prepare_focus (ui.move_highlighting_up_push_button),
            qPrintable (focus_diagnostics (ui.move_highlighting_up_push_button)));
  ui.move_highlighting_up_push_button->setFocus (Qt::TabFocusReason);
  QTRY_VERIFY2_WITH_TIMEOUT (QApplication::focusWidget () == ui.move_highlighting_up_push_button,
                            qPrintable (focus_diagnostics (ui.move_highlighting_up_push_button)), 10000);
  QTRY_VERIFY (isFullyVisible (ui.move_highlighting_up_push_button, colors_scroll_area));
  QCOMPARE (ui.move_highlighting_up_push_button->nextInFocusChain (),
            ui.move_highlighting_down_push_button);
  QCOMPARE (ui.move_highlighting_down_push_button->previousInFocusChain (),
            ui.move_highlighting_up_push_button);
  QVERIFY2 (prepare_focus (ui.move_highlighting_down_push_button),
            qPrintable (focus_diagnostics (ui.move_highlighting_down_push_button)));
  ui.move_highlighting_down_push_button->setFocus (Qt::TabFocusReason);
  QTRY_VERIFY2_WITH_TIMEOUT (QApplication::focusWidget () == ui.move_highlighting_down_push_button,
                            qPrintable (focus_diagnostics (ui.move_highlighting_down_push_button)), 10000);
  QTRY_VERIFY (isFullyVisible (ui.move_highlighting_down_push_button, colors_scroll_area));
}

void TestConfigurationDialogLayout::queuedRevealIgnoresUnfocusedControl ()
{
  DialogFixture fixture;
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  ui.configuration_tabs->setCurrentWidget (ui.advanced_tab);
  showDialog (dialog, {620, 360});
  dialog.raise ();
  dialog.activateWindow ();
  QTRY_VERIFY (dialog.isActiveWindow ());

  auto * footer_button = ui.configuration_dialog_button_box->button (QDialogButtonBox::Ok);
  footer_button->setFocus ();
  QCOMPARE (QApplication::focusWidget (), footer_button);
  auto * scroll_area = SettingsDialogLayout::pageScrollArea (ui.advanced_tab);
  QCoreApplication::sendPostedEvents (scroll_area, QEvent::MetaCall);
  auto * scroll_bar = scroll_area->verticalScrollBar ();
  QVERIFY (scroll_bar->maximum () > scroll_bar->minimum ());
  scroll_bar->setValue (scroll_bar->minimum ());
  auto * target = ui.pbTestCloudlog;
  QVERIFY (!isFullyVisible (target, scroll_area));

  // Move focus away before the queued reveal gets a chance to scroll.
  target->setFocus (Qt::TabFocusReason);
  QCOMPARE (QApplication::focusWidget (), target);
  footer_button->setFocus (Qt::TabFocusReason);
  QCOMPARE (QApplication::focusWidget (), footer_button);
  QCoreApplication::sendPostedEvents (scroll_area, QEvent::MetaCall);
  QCOMPARE (scroll_bar->value (), scroll_bar->minimum ());
}

void TestConfigurationDialogLayout::wheelEventsScrollThePage ()
{
  DialogFixture fixture;
  auto& dialog = fixture.dialog;
  auto& ui = fixture.ui;
  ui.configuration_tabs->setCurrentWidget (ui.advanced_tab);
  showDialog (dialog, {620, 360});

  auto * scroll_area = SettingsDialogLayout::pageScrollArea (ui.advanced_tab);
  auto * scroll_bar = scroll_area->verticalScrollBar ();
  QVERIFY (scroll_bar->maximum () > 0);
  auto const button_box_geometry = geometryIn (ui.configuration_dialog_button_box, &dialog);

  scroll_bar->setValue (scroll_bar->minimum ());
  sendWheelEvent (scroll_area->viewport (), {0, -120});
  QVERIFY (scroll_bar->value () > scroll_bar->minimum ());
  QCOMPARE (geometryIn (ui.configuration_dialog_button_box, &dialog), button_box_geometry);

}

void TestConfigurationDialogLayout::colorsPageOwnsVerticalScrolling ()
{
  // Match Configuration::impl::impl, which installs page scroll areas before attaching models.
  QDialog dialog;
  Ui::configuration_dialog ui;
  ui.setupUi (&dialog);
  SettingsDialogLayout::install (ui);
  DecodeHighlightingModel highlighting_model;
  highlighting_model.set_font (dialog.font ());
  ui.highlighting_list_view->setModel (&highlighting_model);

  ui.configuration_tabs->setCurrentWidget (ui.colors_tab);
  showDialog (dialog, {900, 920});
  auto const * model = ui.highlighting_list_view->model ();
  QVERIFY (model);
  auto const last_row = model->index (model->rowCount () - 1, 0);
  QVERIFY (last_row.isValid ());
  QVERIFY (ui.highlighting_list_view->viewport ()->rect ().contains (
    ui.highlighting_list_view->visualRect (last_row)));

  dialog.resize ({620, 360});
  settleLayouts ();

  auto * page_scroll_area = SettingsDialogLayout::pageScrollArea (ui.colors_tab);
  auto * page_scroll_bar = page_scroll_area->verticalScrollBar ();
  QCOMPARE (ui.highlighting_list_view->model ()->rowCount (), 16);
  QCOMPARE (ui.highlighting_list_view->verticalScrollBarPolicy (), Qt::ScrollBarAlwaysOff);
  QCOMPARE (ui.highlighting_list_view->verticalScrollBar ()->maximum (), 0);
  QVERIFY (page_scroll_bar->maximum () > 0);
  QVERIFY (ui.highlighting_list_view->viewport ()->rect ().contains (
    ui.highlighting_list_view->visualRect (last_row)));

  page_scroll_bar->setValue (page_scroll_bar->minimum ());
  sendWheelEvent (ui.highlighting_list_view->viewport (), {0, -120});
  QVERIFY (page_scroll_bar->value () > page_scroll_bar->minimum ());
  QCOMPARE (ui.highlighting_list_view->verticalScrollBar ()->value (), 0);
}

void TestConfigurationDialogLayout::audioPathsFollowInterfaceTheme ()
{
  DialogFixture fixture;
  auto& ui = fixture.ui;
  ui.configuration_tabs->setCurrentWidget (ui.audio_tab);
  showDialog (fixture.dialog, {827, 705});

  auto const original_sheet = qApp->styleSheet ();
  auto const font = qApp->font ();
  Theme theme {*qApp};
  auto const restore_appearance = qScopeGuard ([&] {
    theme.apply (Theme::Id::Light, font);
    qApp->setStyleSheet (original_sheet);
  });
  for (auto const dark : {false, true, false})
    {
      theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
      settleLayouts ();
      for (auto * label : {ui.save_path_display_label, ui.azel_path_display_label})
        {
          auto const rendered = label->grab ().toImage ();
          QVERIFY (!rendered.isNull ());
          QCOMPARE (rendered.pixelColor (rendered.width () - 2, rendered.height () / 2),
                    qApp->palette ().color (QPalette::Base));
          QCOMPARE (label->palette ().color (QPalette::WindowText),
                    qApp->palette ().color (QPalette::Text));
        }
    }
}

void TestConfigurationDialogLayout::menuActionButtonsReservePopupIndicatorSpace ()
{
  DialogFixture fixture;
  auto& ui = fixture.ui;
  auto const original_sheet = qApp->styleSheet ();
  auto const font = qApp->font ();
  Theme theme {*qApp};
  auto const restore = qScopeGuard ([&] {
    theme.apply (Theme::Id::Light, font);
    qApp->setStyleSheet (original_sheet);
  });

  QPushButton * const buttons[] {
    ui.frequencies_actions_tool_button,
    ui.stations_actions_tool_button,
    ui.highlighting_actions_tool_button,
    ui.color_presets_tool_button,
    ui.reset_highlighting_tool_button,
  };
  for (auto * button : buttons)
    {
      QVERIFY (!button->autoDefault ());
      auto * menu = new QMenu {button};
      menu->addAction (QStringLiteral ("Item"));
      button->setMenu (menu);
    }

  for (auto id : {Theme::Id::Light, Theme::Id::Dark, Theme::Id::ColorblindSafe})
    {
      theme.apply (id, font);
      showDialog (fixture.dialog, {900, 760});
      for (auto * button : buttons)
        {
          QPushButton plain {QStringLiteral ("."), button->parentWidget ()};
          plain.setAutoDefault (false);
          plain.ensurePolished ();
          auto const short_label_width = plain.sizeHint ().width ();
          plain.setText (button->text ());
          button->ensurePolished ();
          auto const text_width = button->fontMetrics ().horizontalAdvance (button->text ());
          auto const indicator = button->style ()->pixelMetric (QStyle::PM_MenuButtonIndicator, nullptr, button);
          QVERIFY2 (button->sizeHint ().width () >= text_width + qMax (0, indicator),
                    qPrintable (QString {"%1 menuHint=%2 textWidth=%3 indicator=%4"}
                      .arg (button->objectName ())
                      .arg (button->sizeHint ().width ())
                      .arg (text_width)
                      .arg (indicator)));
          if (plain.sizeHint ().width () > short_label_width && indicator > 0)
            QVERIFY2 (button->sizeHint ().width () > plain.sizeHint ().width (),
                      qPrintable (QString {"%1 menuHint=%2 plainHint=%3 indicator=%4"}
                        .arg (button->objectName ())
                        .arg (button->sizeHint ().width ())
                        .arg (plain.sizeHint ().width ())
                        .arg (indicator)));
        }
    }
}

QTEST_MAIN (TestConfigurationDialogLayout)

#include "test_configuration_dialog_layout.moc"
