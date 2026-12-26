// SPDX-License-Identifier: GPL-3.0-or-later
#include <QApplication>
#include <QAccessible>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QImage>
#include <QPainter>
#include <QVBoxLayout>
#include <QTest>
#include <QTextDocumentFragment>
#include "models/Bands.hpp"
#include "widgets/BandComboBox.hpp"
#include "widgets/CompactButtonSize.hpp"
#include "widgets/CurrentPageHeightStackedWidget.hpp"
#include "widgets/FormColumnAlignment.hpp"
#include "widgets/MainWindowHelp.hpp"
#include "widgets/TxDriveSlider.hpp"

class CompactControlsTest : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void modeShortcutHelp ()
  {
    QWidget strip;
    QHBoxLayout layout {&strip};
    struct {
      QPushButton *houndButton, *ft8Button, *ft4Button, *msk144Button, *q65Button, *jt65Button, *echoButton;
    } ui {new QPushButton {"H"}, new QPushButton {"FT8"}, new QPushButton {"FT4"}, new QPushButton {"MSK"},
          new QPushButton {"Q65"}, new QPushButton {"JT65"}, new QPushButton {"Echo"}};
    auto const buttons = {ui.houndButton, ui.ft8Button, ui.ft4Button, ui.msk144Button,
                          ui.q65Button, ui.jt65Button, ui.echoButton};
    for (auto * button : buttons) layout.addWidget (button);
    ui.houndButton->setCheckable (true);
    layout.activate ();
    auto const snapshot = [&] {
      QVariantList state;
      for (auto * button : buttons)
        state << button->text () << button->geometry () << button->sizeHint ()
              << int (button->focusPolicy ()) << button->isChecked () << button->isEnabled ();
      return state;
    };
    using Op = SpecialOperatingActivity;
    auto const update = [&] (QString const& mode, Op activity, bool superFox = false) {
      ui.houndButton->setChecked (activity == Op::HOUND);
      auto const before = snapshot ();
      MainWindowHelp::updateModeHelp (ui, mode, activity, superFox);
      layout.activate ();
      QCOMPARE (snapshot (), before);
      for (auto * button : buttons)
        {
          auto * accessible = QAccessible::queryAccessibleInterface (button);
          QVERIFY (accessible);
          QCOMPARE (accessible->text (QAccessible::Name), button->accessibleName ());
          QCOMPARE (accessible->text (QAccessible::Description), button->accessibleDescription ());
          QCOMPARE (QTextDocumentFragment::fromHtml (button->toolTip ()).toPlainText (), button->accessibleDescription ());
        }
    };
    update ("FT8", Op::NONE);
    QStringList names;
    for (auto * button : buttons) names << button->accessibleName ();
    QCOMPARE (names, QStringList ({"FT8 Hound mode", "FT8 mode", "FT4 mode", "MSK144 mode",
                                  "Q65 mode", "JT65 mode", "Echo mode"}));
    QString const enter = "Enter FT8 Hound on the current dial frequency.";
    QString const enable = " Right-click to turn on SuperFox.";
    QString const disable = " Right-click to turn off SuperFox.";
    QString const enableActivity = " Right-click to turn on the selected special activity if this mode supports it.";
    QString const disableActivity = " Right-click to turn off the current special activity without retuning.";
    QCOMPARE (ui.houndButton->accessibleDescription (), enter + enable);
    QCOMPARE (ui.ft8Button->accessibleDescription (), "FT8 is active. Selecting it again may retune to a working frequency." + enableActivity);
    update ("FT8", Op::HOUND);
    QCOMPARE (ui.houndButton->accessibleDescription (), "Hound is active. Return to ordinary FT8 without changing the dial frequency." + enable);
    QCOMPARE (ui.ft8Button->accessibleDescription (), "Turn off Hound and return to ordinary FT8. The dial may retune to a working frequency." + disableActivity);
    QCOMPARE (ui.msk144Button->accessibleDescription (), "MSK144 is unavailable with the current special activity.");
    update ("FT8", Op::HOUND, true);
    QCOMPARE (ui.houndButton->accessibleDescription (), "Hound is active for SuperFox. Return to ordinary FT8 without changing the dial frequency." + disable);
    update ("FT8", Op::NONE, true);
    QCOMPARE (ui.houndButton->accessibleDescription (), enter + disable);
    update ("FT8", Op::FOX, true);
    QCOMPARE (ui.houndButton->accessibleDescription (), "SuperFox is active. " + enter + disable);
    update ("FT8", Op::FOX);
    QCOMPARE (ui.houndButton->accessibleDescription (), "Fox is active. " + enter + enable);
    QCOMPARE (ui.ft8Button->accessibleDescription (), "Turn off Fox and return to ordinary FT8. The dial may retune to a working frequency." + disableActivity);
    update ("FT8", Op::NA_VHF);
    QCOMPARE (ui.ft8Button->accessibleDescription (), "FT8 is active. Selecting it again may retune to a working frequency." + disableActivity);
    update ("FT8", Op::NONE);
    QCOMPARE (ui.ft8Button->accessibleDescription (), "FT8 is active. Selecting it again may retune to a working frequency." + enableActivity);
    QCOMPARE (ui.msk144Button->accessibleDescription (), "Switch to MSK144.");
#ifdef Q_OS_MACOS
    QString const pileup = " Cmd+right-click to select Q65 Pileup.";
#else
    QString const pileup = " Ctrl+right-click to select Q65 Pileup.";
#endif
    QCOMPARE (ui.q65Button->accessibleDescription (), "Switch to Q65." + pileup);
    update ("Q65", Op::Q65_PILEUP);
    QCOMPARE (ui.q65Button->accessibleDescription (), "Leave Q65 Pileup. The dial may retune to a working frequency. Your Tx 1 setting is restored unless your callsign requires Tx 1.");
    update ("Q65", Op::NONE);
    QCOMPARE (ui.q65Button->accessibleDescription (), "Q65 is active. Selecting it again may retune to a working frequency." + pileup);
    update ("FT4", Op::NONE);
    QCOMPARE (ui.ft4Button->accessibleDescription (), "FT4 is active. Selecting it again may retune to a working frequency.");
    QCOMPARE (ui.houndButton->accessibleDescription (), enter + " Right-click to turn on SuperFox and switch to FT8 without retuning.");
    update ("FT4", Op::NONE, true);
    QCOMPARE (ui.houndButton->accessibleDescription (), enter + " Right-click to turn off SuperFox and switch to FT8 without retuning.");
    for (auto activity : {Op::FIELD_DAY, Op::RTTY, Op::WW_DIGI, Op::FOX, Op::HOUND, Op::ARRL_DIGI, Op::Q65_PILEUP})
      {
        update (activity == Op::Q65_PILEUP ? "Q65" : "FT8", activity);
        QCOMPARE (ui.msk144Button->accessibleDescription (), "MSK144 is unavailable with the current special activity.");
        QVERIFY (ui.msk144Button->isEnabled ());
      }
    for (auto activity : {Op::NONE, Op::NA_VHF, Op::EU_VHF})
      {
        update ("FT8", activity);
        QCOMPARE (ui.msk144Button->accessibleDescription (), "Switch to MSK144.");
      }
    update ("MSK144", Op::EU_VHF);
    QCOMPARE (ui.msk144Button->accessibleDescription (), "MSK144 is active. Selecting it again may retune to a working frequency.");
    update ("MSK144", Op::FIELD_DAY);
    QCOMPARE (ui.msk144Button->accessibleDescription (), "MSK144 is unavailable with the current special activity.");
    QCOMPARE (ui.ft8Button->accessibleDescription (), "Switch to FT8." + disableActivity);
    update ("MSK144", Op::NONE);
    QCOMPARE (ui.msk144Button->accessibleDescription (), "MSK144 is active. Selecting it again may retune to a working frequency.");
    update ("JT65", Op::NONE);
    QCOMPARE (ui.jt65Button->accessibleDescription (), "JT65 is active. Selecting it again may retune to a working frequency. Right-click to switch to JT9.");
    update ("Echo", Op::NONE);
    QCOMPARE (ui.echoButton->accessibleDescription (), "Echo is active. Selecting it again may retune to a working frequency.");
    QCOMPARE (ui.jt65Button->accessibleDescription (), "Switch to JT65. Right-click to switch to JT9.");
  }

  void viewHelp ()
  {
    QCheckBox menus {"Menus"};
    QAction swl {"SWL Mode"};
    swl.setCheckable (true);
    menus.setChecked (true);
    MainWindowHelp::setViewHelp (&menus, &swl);
    QCOMPARE (menus.accessibleName (), "Menus");
    QCOMPARE (menus.accessibleDescription (), "Show or hide the menu bar. Hiding it reduces spacing and keeps the operating controls visible.");
    QCOMPARE (menus.toolTip (), menus.accessibleDescription ());
    QVERIFY (menus.statusTip ().isEmpty ());
    QCOMPARE (swl.toolTip (), "Hide the lower operating controls for listening. Transmit remains available. The MSK144 SWL decoder setting is unchanged.");
    QVERIFY (swl.statusTip ().isEmpty ());
    QCOMPARE (swl.text (), "SWL Mode");
    QVERIFY (menus.isChecked ());
    QVERIFY (!swl.isChecked ());
  }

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
