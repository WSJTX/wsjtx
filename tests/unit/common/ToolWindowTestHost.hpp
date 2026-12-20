#ifndef TOOLWINDOWTESTHOST_HPP
#define TOOLWINDOWTESTHOST_HPP

#include <QAccessible>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QWidget>
#include <QtTest>

class ToolWindowTestHost final : public QWidget
{
public:
  // The two edits bracket the panel in the host's native focus chain.
  void checkTabOrder (QStringList const& names)
  {
    QLineEdit after {this};
    setAttribute (Qt::WA_DontShowOnScreen);
    show ();
    after.show ();
    before.setFocus ();
    QCOMPARE (focusWidget (), &before);
    QList<QWidget *> path {&before};
    for (auto const& name : names)
      {
        QTest::keyClick (path.last (), Qt::Key_Tab);
        auto * control = focusWidget ();
        QVERIFY (control);
        // Cocoa can restrict traversal to controls with the full StrongFocus policy.
        QVERIFY2 ((control->focusPolicy () & Qt::StrongFocus) == Qt::StrongFocus, qPrintable (name));
        auto * accessible = QAccessible::queryAccessibleInterface (control);
        QVERIFY (accessible);
        // On Unix an editable combo reports its value as its name. Its editor has the label.
        if (accessible->role () == QAccessible::ComboBox)
          {
            accessible = accessible->focusChild ();
            QVERIFY (accessible);
          }
        QCOMPARE (accessible->text (QAccessible::Name), name);
        path.append (control);
      }
    QTest::keyClick (path.last (), Qt::Key_Tab);
    QCOMPARE (focusWidget (), &after);
    while (!path.isEmpty ())
      {
        QTest::keyClick (focusWidget (), Qt::Key_Tab, Qt::ShiftModifier);
        QCOMPARE (focusWidget (), path.takeLast ());
      }
  }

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

  QLineEdit before {this};
  int cancels {0};
};

#endif
