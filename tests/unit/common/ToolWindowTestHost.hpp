#ifndef TOOLWINDOWTESTHOST_HPP
#define TOOLWINDOWTESTHOST_HPP

#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QScreen>
#include <QSettings>
#include <QVBoxLayout>
#include <QWidget>
#include <QtTest>

class ToolWindowTestHost final : public QWidget
{
public:
  // Links, tables and exclusive buttons need application focus even in a hidden test host.
  void activate ()
  {
    setAttribute (Qt::WA_DontShowOnScreen);
    show ();
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QApplication::setActiveWindow (this);
    QT_WARNING_POP
    QVERIFY (isActiveWindow ());
  }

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
        // On Unix Qt reports the combo's current value as its accessible name.
        if (auto * combo = qobject_cast<QComboBox *> (control))
          {
            QCOMPARE (combo->accessibleName (), name);
            if (combo->isEditable ())
              {
                auto * editor = QAccessible::queryAccessibleInterface (combo->lineEdit ());
                QVERIFY (editor);
                QCOMPARE (editor->text (QAccessible::Name), name);
              }
          }
        else QCOMPARE (accessible->text (QAccessible::Name), name);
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

  template<typename MakeWindow>
  static void checkGeometry (QSettings& settings, QString const& key, MakeWindow make_window,
                             bool escape_closes = true, Qt::WindowType type = Qt::Window,
                             QStringList const& extra_keys = {})
  {
    QByteArray saved;
    {
      auto window = make_window (nullptr);
      QVERIFY (window->isWindow ());
      QCOMPARE (window->windowType (), type);
      window->setAttribute (Qt::WA_DontShowOnScreen);
      window->show ();
      window->move (window->screen ()->availableGeometry ().topLeft () + QPoint {45, 55});
      auto const geometry = window->saveGeometry ();
      QVERIFY (!settings.contains (key));
      QTest::keyClick (window.get (), Qt::Key_Escape);
      QCOMPARE (window->isVisible (), !escape_closes);
      if (!escape_closes) QVERIFY (window->close ());
      saved = settings.value (key).toByteArray ();
      QCOMPARE (saved, geometry);
    }
    {
      QWidget expected;
      QVERIFY (expected.restoreGeometry (saved));
      auto restored = make_window (nullptr);
      QCOMPARE (restored->geometry (), expected.geometry ());
    }

    QList<QVariant> extra_values;
    for (auto const& extra_key : extra_keys) extra_values.append (settings.value (extra_key));
    ToolWindowTestHost host;
    host.setAttribute (Qt::WA_DontShowOnScreen);
    QVBoxLayout layout {&host};
    layout.setContentsMargins (0, 0, 0, 0);
    host.resize (1000, 600);
    auto const host_geometry = host.geometry ();
    {
      auto child = make_window (&host);
      QVERIFY (!child->isWindow ());
      QCOMPARE (child->windowFlags (), QWidget {&host}.windowFlags ());
      QCOMPARE (child->pos (), QPoint {});
      QCOMPARE (child->maximumWidth (), QWIDGETSIZE_MAX);
      layout.addWidget (child.get ());
      host.show ();
      QCOMPARE (host.geometry (), host_geometry);
      QCOMPARE (child->geometry (), host.rect ());
      QTest::keyClick (child.get (), Qt::Key_Escape);
      QVERIFY (child->isVisible ());
      QCOMPARE (host.cancels, 1);
      QVERIFY (child->close ());
    }
    QCOMPARE (host.geometry (), host_geometry);
    QCOMPARE (settings.value (key).toByteArray (), saved);
    for (int i = 0; i < extra_keys.size (); ++i)
      QCOMPARE (settings.value (extra_keys.at (i)), extra_values.at (i));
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
