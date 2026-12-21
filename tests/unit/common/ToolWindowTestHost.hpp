#ifndef TOOLWINDOWTESTHOST_HPP
#define TOOLWINDOWTESTHOST_HPP

#include <QKeyEvent>
#include <QKeySequence>
#include <QWidget>
#include <QtTest>

class ToolWindowTestHost final : public QWidget
{
public:
  void checkChild (QWidget& child)
  {
    QVERIFY (!child.isWindow ());
    QCOMPARE (child.windowFlags (), QWidget {this}.windowFlags ());
    QCOMPARE (child.pos (), QPoint {});
    // A host may place a child outside the desktop's coordinate range.
    QPoint const position {-3000, -3000};
    child.move (position);
    setAttribute (Qt::WA_DontShowOnScreen);
    show ();
    QCOMPARE (child.pos (), position);
    QTest::keyClick (&child, Qt::Key_Escape);
    QVERIFY (child.isVisible ());
    QCOMPARE (cancels, 1);
  }

private:
  void keyPressEvent (QKeyEvent * event) override
  {
    if (event->matches (QKeySequence::Cancel)) ++cancels;
    else QWidget::keyPressEvent (event);
  }

  int cancels {0};
};

#endif
