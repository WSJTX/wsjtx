#include "messageaveraging.h"
#include "WindowGeometryGuard.hpp"

#include <QSettings>
#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QTextCharFormat>

#include "SettingsGroup.hpp"
#include "qt_helpers.hpp"
#include "ui_messageaveraging.h"

#include "moc_messageaveraging.cpp"

MessageAveraging::MessageAveraging(QSettings * settings, QFont const& font, QWidget *parent) :
  QWidget(parent),
  settings_ {settings},
  ui(new Ui::MessageAveraging)
{
  ui->setupUi(this);
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Message Averaging"));
  ui->msgAvgPlainTextEdit->setReadOnly (true);
  ui->msgAvgPlainTextEdit->setAccessibleName (tr ("Averaged messages"));
  ui->msgAvgPlainTextEdit->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  changeFont (font);
  read_settings ();
  ui->header_label->setText("   UTC  Sync    DT  Freq   ");
}

MessageAveraging::~MessageAveraging()
{
  write_settings ();
}

void MessageAveraging::changeFont (QFont const& font)
{
  ui->header_label->setStyleSheet (font_as_stylesheet (font));
  ui->msgAvgPlainTextEdit->setStyleSheet (font_as_stylesheet (font));
  setContentFont (font);
  updateGeometry ();
}

void MessageAveraging::setContentFont(QFont const& font)
{
  ui->msgAvgPlainTextEdit->setFont (font);
  QTextCharFormat charFormat;
  charFormat.setFont (font);
  ui->msgAvgPlainTextEdit->selectAll ();
  auto cursor = ui->msgAvgPlainTextEdit->textCursor ();
  cursor.mergeCharFormat (charFormat);
  cursor.clearSelection ();
  cursor.movePosition (QTextCursor::End);

  // position so viewport scrolled to left
  cursor.movePosition (QTextCursor::Up);
  cursor.movePosition (QTextCursor::StartOfLine);

  ui->msgAvgPlainTextEdit->setTextCursor (cursor);
  ui->msgAvgPlainTextEdit->ensureCursorVisible ();
}

void MessageAveraging::read_settings ()
{
  if (!isWindow ()) return;
  SettingsGroup group {settings_, "MessageAveraging"};
  WindowGeometryGuard::restore (*this, settings_->value ("window/geometry").toByteArray ());
}

void MessageAveraging::write_settings ()
{
  if (!isWindow ()) return;
  SettingsGroup group {settings_, "MessageAveraging"};
  settings_->setValue ("window/geometry", saveGeometry ());
}

void MessageAveraging::closeEvent (QCloseEvent * event)
{
  write_settings ();
  QWidget::closeEvent (event);
}

void MessageAveraging::keyPressEvent (QKeyEvent * event)
{
  if (isWindow () && event->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  QWidget::keyPressEvent (event);
}

void MessageAveraging::displayAvg(QString const& t)
{
  ui->msgAvgPlainTextEdit->setPlainText(t);
}
