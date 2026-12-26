// SPDX-License-Identifier: GPL-3.0-or-later
#include "DecodePane.hpp"

#include <QCoreApplication>
#include <QLabel>
#include <QScrollBar>
#include <QVBoxLayout>

#include "displaytext.h"
#include "qt_helpers.hpp"

DecodePane::DecodePane (QWidget * parent)
  : QWidget {parent}
  , title_ {new QLabel {this}}
  , headings_ {new QLabel {this}}
  , display_ {new DisplayText {this}}
{
  auto * column = new QVBoxLayout {this};
  column->setContentsMargins (0, 0, 0, 0);
  column->setSpacing (6);
  column->addWidget (title_);
  column->addWidget (headings_);
  column->addWidget (display_);

  title_->setAlignment (Qt::AlignCenter);
  headings_->setMinimumSize (300, 20);
  headings_->setAutoFillBackground (true);
  headings_->setTextFormat (Qt::PlainText);
  headings_->setIndent (5);
  display_->setVerticalScrollBarPolicy (Qt::ScrollBarAlwaysOn);
  display_->setHorizontalScrollBarPolicy (Qt::ScrollBarAsNeeded);
  display_->setCursorWidth (0);
  display_->setTextInteractionFlags (Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
  setFocusProxy (display_);
  connect (display_->horizontalScrollBar (), &QScrollBar::sliderMoved, this,
           [this] (int position) { horizontalPosition_ = position; });
}

void DecodePane::setRole (Role role)
{
  bool const bandActivity = role == Role::BandActivity;
  layout ()->setObjectName (bandActivity ? "verticalLayout_3" : "verticalLayout_9");
  title_->setObjectName (bandActivity ? "lh_decodes_title_label" : "rh_decodes_title_label");
  headings_->setObjectName (bandActivity ? "lh_decodes_headings_label" : "rh_decodes_headings_label");
  display_->setObjectName (bandActivity ? "decodedTextBrowser" : "decodedTextBrowser2");
  // Match the 500 px title cap on Band Activity from the original form.
  title_->setMaximumWidth (bandActivity ? 500 : QWIDGETSIZE_MAX);

  // Preserve the MainWindow translation context used by existing .ts files.
  title_->setText (bandActivity ? QCoreApplication::translate ("MainWindow", "Band Activity")
                                : QCoreApplication::translate ("MainWindow", "Rx Frequency"));
  headings_->setText (QCoreApplication::translate ("MainWindow", "UTC           dB            DT           Freq          Dr "));
  headings_->setAccessibleDescription (QCoreApplication::translate ("MainWindow", "Columns: UTC dB DT Freq Message."));
  if (bandActivity)
    {
      title_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Band Activity decode pane title"));
      title_->setAccessibleDescription (QCoreApplication::translate ("MainWindow", "Title for the Band Activity decoded messages pane."));
      headings_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Band Activity decoded messages headings"));
      display_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Band Activity decoded messages"));
      display_->setAccessibleDescription (QCoreApplication::translate ("MainWindow", "Decoded messages in the Band Activity pane. Columns: UTC dB DT Freq Message."));
    }
  else
    {
      title_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Rx Frequency decode pane title"));
      title_->setAccessibleDescription (QCoreApplication::translate ("MainWindow", "Title for the Rx Frequency decoded messages pane."));
      headings_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Rx Frequency decoded messages headings"));
      display_->setAccessibleName (QCoreApplication::translate ("MainWindow", "Rx Frequency decoded messages"));
      display_->setAccessibleDescription (QCoreApplication::translate ("MainWindow", "Decoded messages in the Rx Frequency pane. Columns: UTC dB DT Freq Message."));
    }
}

void DecodePane::setTitle (QString const& title)
{
  title_->setText (title);
}

void DecodePane::setHeadings (QString const& headings)
{
  headings_->setText (headings);
}

void DecodePane::updateAccessibility ()
{
  auto const title = title_->text ();
  auto const headings = headings_->text ().simplified ();
  auto const description = headings.isEmpty () ? QString {"No column headings are shown."}
                                               : QString {"Columns: %1."}.arg (headings);
  title_->setAccessibleName (QString {"%1 decode pane title"}.arg (title));
  title_->setAccessibleDescription (QString {"Title for the %1 decoded messages pane."}.arg (title));
  headings_->setAccessibleName (QString {"%1 decoded messages headings"}.arg (title));
  headings_->setAccessibleDescription (description);
  display_->setAccessibleName (QString {"%1 decoded messages"}.arg (title));
  display_->setAccessibleDescription (QString {"Decoded messages in the %1 pane. %2"}.arg (title).arg (description));
}

void DecodePane::setContentFont (QFont const& font)
{
  set_widget_font_style (headings_, font);
  display_->setContentFont (font);
}

void DecodePane::setTitleVisible (bool visible)
{
  title_->setVisible (visible);
}

void DecodePane::setHeadingsVisible (bool visible)
{
  headings_->setVisible (visible);
}

void DecodePane::setSpacing (int spacing)
{
  layout ()->setSpacing (spacing);
}

void DecodePane::restoreHorizontalScroll ()
{
  if (horizontalPosition_) display_->horizontalScrollBar ()->setValue (horizontalPosition_);
}
