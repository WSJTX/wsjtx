// SPDX-License-Identifier: GPL-3.0-or-later
#include <QApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QImage>
#include <QPainter>
#include <QVBoxLayout>
#include <QTest>
#include "models/Bands.hpp"
#include "widgets/BandComboBox.hpp"
#include "widgets/CompactButtonSize.hpp"
#include "widgets/CurrentPageHeightStackedWidget.hpp"
#include "widgets/FormColumnAlignment.hpp"
#include "widgets/TxDriveSlider.hpp"

class CompactControlsTest : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void bandNamesFitWithoutScrolling ()
  {
    Bands const bands;
    QStringList names {Bands::oob ()};
    for (auto const& name : bands) names << name;

    BandComboBox box;
    box.updateMinimumWidth (bands);
    QVERIFY (box.minimumWidth () > 0);
    box.setEditable (true);
    box.setSizeAdjustPolicy (QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box.addItem ("24048.200");
    auto * editor = box.lineEdit ();
    auto font = box.font ();
    QList<int> widths;
    for (int points : {9, 14, 9})
      {
        font.setPointSize (points);
        box.setFont (font);
        box.updateMinimumWidth (bands);
        widths << box.minimumWidth ();
        box.resize (box.minimumWidth (), box.sizeHint ().height ());
        for (auto const& name : names)
          {
            box.setEditText (name);
            editor->home (false);
            auto const start = box.grab ().toImage ();
            editor->end (false);
            QVERIFY2 (start == box.grab ().toImage (), qPrintable (name));
          }
      }
    QVERIFY (widths.at (1) > widths.first ());
    QCOMPARE (widths.last (), widths.first ());
  }

  void currentStackPageHeight ()
  {
    CurrentPageHeightStackedWidget stack;
    auto makePage = [&stack] (int rows)
      {
        auto * page = new QWidget {&stack};
        auto * layout = new QVBoxLayout {page};
        for (int row = 0; row < rows; ++row)
          layout->addWidget (new QPushButton {QString::number (row), page});
        return page;
      };
    auto * shortPage = makePage (2);
    auto * tallPage = makePage (6);
    stack.addWidget (shortPage);
    stack.addWidget (tallPage);
    stack.ensurePolished ();

    stack.setCurrentWidget (shortPage);
    QCOMPARE (stack.sizeHint ().height (), shortPage->sizeHint ().height ());
    QVERIFY (stack.sizeHint ().height () < tallPage->sizeHint ().height ());

    stack.setCurrentWidget (tallPage);
    QCOMPARE (stack.sizeHint ().height (), tallPage->sizeHint ().height ());
  }

  void formColumnControlsLineUp ()
  {
    QWidget panel;
    auto * grid = new QGridLayout {&panel};
    QList<QLabel *> labels;
    QList<QSpinBox *> boxes;
    int row = 0;
    for (auto const& text : {QStringLiteral ("Submode"), QStringLiteral ("F Tol"),
                             QStringLiteral ("Max Drift")})
      {
        auto * label = new QLabel {text, &panel};
        auto * box = new QSpinBox {&panel};
        box->setMaximum (row == 1 ? 1000 : 9);
        box->setSizePolicy (QSizePolicy::Fixed, QSizePolicy::Fixed);
        auto * line = new QHBoxLayout;
        line->setSpacing (4);
        line->addWidget (label);
        line->addWidget (box);
        grid->addLayout (line, row++, 0, Qt::AlignLeft);
        labels << label;
        boxes << box;
      }
    alignFormColumn ({labels[0], labels[1], labels[2]}, {boxes[0], boxes[1], boxes[2]});
    panel.adjustSize ();
    grid->activate ();

    for (auto * box : boxes)
      {
        QCOMPARE (box->x (), boxes[0]->x ());
        QCOMPARE (box->width (), boxes[1]->width ());
        QVERIFY (box->width () >= box->minimumSizeHint ().width ());
      }
    QVERIFY (boxes[0]->x () >= labels[2]->x () + labels[2]->sizeHint ().width ());
  }

  void scaleColorContrast ()
  {
    // Light desktop palette whose Mid sits almost on the window background.
    QPalette pale;
    pale.setColor (QPalette::Window, QColor {250, 249, 248});
    pale.setColor (QPalette::Mid, QColor {240, 240, 240});
    pale.setColor (QPalette::WindowText, QColor {30, 30, 30});
    QCOMPARE (TxDriveSlider::scaleColor (pale).lightness (), QColor (30, 30, 30).lightness ());

    // Distinct Mid keeps its lightness and loses its hue.
    QPalette normal;
    normal.setColor (QPalette::Window, QColor {239, 239, 239});
    normal.setColor (QPalette::Mid, QColor {40, 120, 200});
    normal.setColor (QPalette::WindowText, QColor {0, 0, 0});
    auto const color = TxDriveSlider::scaleColor (normal);
    QCOMPARE (color.lightness (), QColor (40, 120, 200).lightness ());
    QCOMPARE (color.saturation (), 0);
  }
  void nativeSlider ()
  {
#ifndef Q_OS_WIN
    QSKIP ("Native Windows slider contract");
#else
    for (int width : {27, 44})
      for (int value : {0, 225, 450})
        {
          TxDriveSlider actual;
          QSlider reference;
          reference.setTickPosition (QSlider::TicksRight);
          reference.setTickInterval (50);
          for (auto * slider : {static_cast<QSlider *> (&actual), &reference})
            {
              slider->setOrientation (Qt::Vertical);
              slider->setRange (0, 450);
              slider->setInvertedAppearance (true);
              slider->setValue (value);
              slider->resize (width, 200);
              slider->ensurePolished ();
            }
          QCOMPARE (actual.tickPosition (), reference.tickPosition ());
          QCOMPARE (actual.sizeHint (), reference.sizeHint ());
          QCOMPARE (actual.minimumSizeHint (), reference.minimumSizeHint ());
          QCOMPARE (actual.grab ().toImage (), reference.grab ().toImage ());
        }
#endif
  }
  void compactButtons ()
  {
#if defined (Q_OS_WIN)
    auto const families = {QStringLiteral ("Arial"), QStringLiteral ("Segoe UI")};
#elif defined (Q_OS_LINUX)
    auto const families = {QStringLiteral ("DejaVu Sans"), QStringLiteral ("Liberation Sans")};
#else
    QSKIP ("Compact Windows and Linux button contract");
#endif
#if defined (Q_OS_WIN) || defined (Q_OS_LINUX)
    for (auto const& family : families)
      for (int points : {8, 10, 13, 16})
        {
          QPushButton button {QStringLiteral ("Tx &1")};
          button.setFont (QFont {family, points});
          button.ensurePolished ();
          auto shortSize = compactButtonSize (&button);
          QVERIFY (shortSize.width () < button.sizeHint ().width ());
          button.resize (shortSize);
          QStyleOptionButton option;
          option.initFrom (&button);
          auto contents = button.style ()->subElementRect (QStyle::SE_PushButtonContents, &option, &button);
          auto text = button.fontMetrics ().size (Qt::TextShowMnemonic, button.text ());
          QVERIFY (contents.width () >= text.width ());
          QVERIFY (contents.height () >= text.height ());
          for (auto const& label : {QStringLiteral ("&Lookup"),
                                    QStringLiteral ("Add"),
                                    QStringLiteral ("Ignore")})
            {
              button.setText (label);
              button.resize (compactButtonSize (&button));
              option.initFrom (&button);
              contents = button.style ()->subElementRect (
                QStyle::SE_PushButtonContents, &option, &button);
              text = button.fontMetrics ().size (
                Qt::TextShowMnemonic, button.text ());
              QVERIFY (contents.width () >= text.width ());
              QVERIFY (contents.height () >= text.height ());
            }
          button.setText (QStringLiteral ("Translated action label"));
          QVERIFY (compactButtonSize (&button).width () > shortSize.width ());
        }
#endif
  }
};
QTEST_MAIN (CompactControlsTest)
#include "test_mainwindow_compact_controls.moc"
