#include "colorhighlighting.h"
#include "WindowGeometryGuard.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QSettings>
#include <QString>

#include "SettingsGroup.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "Theme.hpp"

#include "ui_colorhighlighting.h"
#include "moc_colorhighlighting.cpp"

namespace
{
  QString css_color (QColor const& color)
  {
    return QStringLiteral ("rgba(%1, %2, %3, %4)")
      .arg (color.red ()).arg (color.green ()).arg (color.blue ()).arg (color.alpha ());
  }
}

ColorHighlighting::ColorHighlighting (QSettings * settings, DecodeHighlightingModel const& highlight_model, QWidget * parent)
  : QWidget {parent}
  , ui {new Ui::ColorHighlighting}
  , settings_ {settings}
{
  ui->setupUi(this);
  if (isWindow ()) setWindowFlags (Qt::Dialog);
  setWindowTitle (QApplication::applicationName () + " - Colors");
  read_settings ();
  set_items (highlight_model);
}

ColorHighlighting::~ColorHighlighting()
{
  if (isVisible ()) write_settings ();
}

void ColorHighlighting::read_settings ()
{
  if (!isWindow ()) return;
  SettingsGroup group {settings_, "ColorScheme"};
  WindowGeometryGuard::restore (*this, settings_->value ("window/geometry").toByteArray ());
}

void ColorHighlighting::write_settings ()
{
  if (!isWindow ()) return;
  SettingsGroup group {settings_, "ColorScheme"};
  settings_->setValue ("window/geometry", saveGeometry ());
}

void ColorHighlighting::closeEvent (QCloseEvent * event)
{
  write_settings ();
  QWidget::closeEvent (event);
}

void ColorHighlighting::keyPressEvent (QKeyEvent * event)
{
  if (isWindow () && event->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  QWidget::keyPressEvent (event);
}

void ColorHighlighting::set_items (DecodeHighlightingModel const& highlighting_model)
{
  int index {0};
  for (auto const& item : highlighting_model.items ())
    {
      QLabel * example;
      QLabel * label;
      switch (index++)
        {
        case 0:
          example = ui->example1_label;
          label = ui->p1_label;
          break;
        case 1:
          example = ui->example2_label;
          label = ui->p2_label;
          break;
        case 2:
          example = ui->example3_label;
          label = ui->p3_label;
          break;
        case 3:
          example = ui->example4_label;
          label = ui->p4_label;
          break;
        case 4:
          example = ui->example5_label;
          label = ui->p5_label;
          break;
        case 5:
          example = ui->example6_label;
          label = ui->p6_label;
          break;
        case 6:
          example = ui->example7_label;
          label = ui->p7_label;
          break;
        case 7:
          example = ui->example8_label;
          label = ui->p8_label;
          break;
        case 8:
          example = ui->example9_label;
          label = ui->p9_label;
          break;
        case 9:
          example = ui->example10_label;
          label = ui->p10_label;
          break;
        case 10:
          example = ui->example11_label;
          label = ui->p11_label;
          break;
        case 11:
          example = ui->example12_label;
          label = ui->p12_label;
          break;
        case 12:
          example = ui->example13_label;
          label = ui->p13_label;
          break;
        case 13:
          example = ui->example14_label;
          label = ui->p14_label;
          break;
        case 14:
          example = ui->example15_label;
          label = ui->p15_label;
          break;
        case 15:
          example = ui->example16_label;
          label = ui->p16_label;
          break;
        default:
          continue;
        }
      auto style_sheet = example->parentWidget ()->styleSheet ();
      auto const colors = Theme::renderText (DecodeHighlightingModel::presentation (item));
      auto const& bg = colors.background;
      auto const fg = Theme::effectiveForeground (bg, colors.foreground);
      if (bg.isValid ()) style_sheet += "; background-color: " + css_color (bg);
      if (fg.isValid ()) style_sheet += "; color: " + css_color (fg);
      example->setStyleSheet (style_sheet);
      example->setEnabled (item.enabled_);
      label->setText (DecodeHighlightingModel::highlight_name (item.type_));
      label->setEnabled (item.enabled_);
    }
}
