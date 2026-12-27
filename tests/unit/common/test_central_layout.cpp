// SPDX-License-Identifier: GPL-3.0-or-later
#include <QAccessible>
#include <QLabel>
#include <QSettings>
#include <QSplitter>
#include <QStyle>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>

#include "commons.h"
#include "widgets/CentralLayout.hpp"
#include "widgets/DecodePane.hpp"
#include "widgets/displaytext.h"
#include "widgets/itoneAndicw.h"

namespace
{
  dec_data_t storage {};

  struct Workspace
  {
    QWidget window;
    DecodePane left {&window}, right {&window};
    QLabel options {"Options", &window}, controls {"Operating controls", &window};
    CentralLayout layout {window, left, right, options, controls};
    QLayout * const column {window.layout ()};
    QSplitter * const splitter {window.findChild<QSplitter *> ("decodes_splitter", Qt::FindDirectChildrenOnly)};

    Workspace ()
    {
      left.setRole (DecodePane::Role::BandActivity);
      right.setRole (DecodePane::Role::RxFrequency);
      options.setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Fixed);
      controls.setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Maximum);
      layout.setDecodeOptionsVisible (false);
      window.resize (1100, 600);
      window.show ();
    }
  };
}

// The real DisplayText links transceiver code that expects application globals.
dec_data_t& dec_data = storage;
int volatile itone[MAX_NUM_SYMBOLS] {};
int volatile icw[NUM_CW_SYMBOLS] {};
float gran () { return 0; }

class TestCentralLayout final : public QObject
{
  Q_OBJECT

private slots:
  void constructsCentralColumnOnHost ()
  {
    Workspace w;
    QVERIFY (qobject_cast<QVBoxLayout *> (w.column));
    QVERIFY (w.splitter);
    QCOMPARE (w.column->objectName (), "verticalLayout_6");
    auto const margin = [&] (QStyle::PixelMetric metric) {
      return w.window.style ()->pixelMetric (metric, nullptr, &w.window);
    };
    QCOMPARE (w.column->contentsMargins (), QMargins (margin (QStyle::PM_LayoutLeftMargin),
                                                      margin (QStyle::PM_LayoutTopMargin),
                                                      margin (QStyle::PM_LayoutRightMargin), 4));
    QCOMPARE (w.column->spacing (), 6);
    QCOMPARE (w.column->count (), 3);
    QCOMPARE (w.column->itemAt (0)->widget (), w.splitter);
    QCOMPARE (w.column->itemAt (1)->widget (), &w.options);
    QCOMPARE (w.column->itemAt (2)->widget (), &w.controls);
    QCOMPARE (w.splitter->orientation (), Qt::Horizontal);
    QCOMPARE (w.splitter->count (), 2);
    QCOMPARE (w.splitter->widget (0), &w.left);
    QCOMPARE (w.splitter->widget (1), &w.right);
    QCOMPARE (w.splitter->handle (0)->objectName (), "qt_splithandle_");
    QCOMPARE (w.splitter->handle (1)->objectName (), "qt_splithandle_");
    auto * accessible = QAccessible::queryAccessibleInterface (&w.window);
    QVERIFY (accessible);
    auto const accessibleIndex = [&] (QObject const * target) {
      for (int i = 0; i < accessible->childCount (); ++i)
        {
          auto * child = accessible->child (i);
          if (child && child->object () == target) return i;
        }
      return -1;
    };
    auto const splitterIndex = accessibleIndex (w.splitter);
    auto const optionsIndex = accessibleIndex (&w.options);
    auto const controlsIndex = accessibleIndex (&w.controls);
    QVERIFY (splitterIndex >= 0 && optionsIndex > splitterIndex && controlsIndex > optionsIndex);
  }

  void rowsAllocateExtraHeightToDecodes ()
  {
    Workspace w;
    QVERIFY (w.column && w.splitter);
    QVERIFY (w.options.isHidden ());
    QCOMPARE (w.splitter->x (), w.controls.x ());
    QCOMPARE (w.splitter->width (), w.controls.width ());
    QCOMPARE (w.controls.y (), w.splitter->geometry ().bottom () + 1 + w.column->spacing ());
    auto const height = w.splitter->height ();
    w.window.resize (w.window.width (), w.window.height () + 100);
    QCOMPARE (w.splitter->height (), height + 100);
    w.layout.setDecodeOptionsVisible (true);
    w.column->activate ();
    QVERIFY (w.options.isVisible ());
    QCOMPARE (w.options.y (), w.splitter->geometry ().bottom () + 1 + w.column->spacing ());
    QCOMPARE (w.controls.y (), w.options.geometry ().bottom () + 1 + w.column->spacing ());
    auto const withControls = w.splitter->geometry ();
    w.layout.setOperatingControlsVisible (false);
    w.column->activate ();
    QVERIFY (w.options.isVisible ());
    QVERIFY (w.controls.isHidden ());
    QVERIFY (w.splitter->height () > withControls.height ());
    w.layout.setOperatingControlsVisible (true);
    w.column->activate ();
    QVERIFY (w.controls.isVisible ());
    QCOMPARE (w.splitter->geometry (), withControls);
  }

  void updateBannerInsertsAndCollapsesAboveDecodes ()
  {
    Workspace w;
    QVERIFY (w.column && w.splitter);
    auto const withoutBanner = w.splitter->geometry ();
    QLabel banner {"Update available"};
    banner.setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Fixed);
    w.layout.addUpdateBanner (&banner);
    w.column->activate ();
    QCOMPARE (w.column->itemAt (0)->widget (), &banner);
    for (int i = 0; i < 2; ++i)
      {
        QVERIFY (banner.isHidden ());
        QCOMPARE (w.splitter->geometry (), withoutBanner);
        banner.show ();
        w.column->activate ();
        QVERIFY (banner.isVisible ());
        QCOMPARE (banner.y (), withoutBanner.y ());
        QCOMPARE (w.splitter->y (), banner.geometry ().bottom () + 1 + w.column->spacing ());
        QCOMPARE (w.splitter->geometry ().bottom (), withoutBanner.bottom ());
        banner.hide ();
        w.column->activate ();
      }
    QCOMPARE (w.splitter->geometry (), withoutBanner);
  }

  void switchingPanesPreservesHistoryAndSelection ()
  {
    Workspace w;
    QVERIFY (w.splitter);
    auto * display = w.right.display ();
    auto * document = display->document ();
    display->setPlainText ("CQ K1ABC FN42\nCQ W1AW FN31");
    display->setTextCursor (document->find ("K1ABC"));
    auto * title = w.left.findChild<QLabel *> ("lh_decodes_title_label");
    auto * headings = w.right.findChild<QLabel *> ("rh_decodes_headings_label");
    QVERIFY (title && headings);
    for (bool menus : {false, true})
      {
        int const spacing = menus ? 6 : 1;
        w.layout.setDecodePresentation (menus, spacing);
        w.layout.setRightDecodeVisible (false);
        QVERIFY (w.right.isHidden ());
        QTRY_COMPARE (w.left.width (), w.splitter->width ());
        QVERIFY (title->isHidden ());
        w.layout.setRightDecodeVisible (true);
        QVERIFY (w.right.isVisible ());
        QCOMPARE (title->isVisible (), menus);
        QCOMPARE (headings->isVisible (), menus);
        QCOMPARE (w.left.layout ()->spacing (), spacing);
        QCOMPARE (w.right.layout ()->spacing (), spacing);
        QCOMPARE (w.right.display (), display);
        QCOMPARE (display->document (), document);
        QCOMPARE (display->toPlainText (), "CQ K1ABC FN42\nCQ W1AW FN31");
        QCOMPARE (display->textCursor ().selectedText (), "K1ABC");
      }
  }

  void splitterStateRoundTripsThroughCommonSettings ()
  {
    Workspace original, reopened;
    QVERIFY (original.splitter && reopened.splitter);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("layout.ini"), QSettings::IniFormat};
    original.splitter->setSizes ({700, 400});
    auto const sizes = original.splitter->sizes ();
    QVERIFY (sizes.first () > sizes.last ());
    settings.beginGroup ("Common");
    original.layout.saveSplitter (settings);
    QCOMPARE (settings.value ("SplitterState").toByteArray (), original.splitter->saveState ());
    reopened.splitter->setSizes ({400, 700});
    QVERIFY (reopened.splitter->sizes () != sizes);
    reopened.layout.restoreSplitter (settings);
    QCOMPARE (reopened.splitter->sizes (), sizes);
  }
};

QTEST_MAIN (TestCentralLayout)
#include "test_central_layout.moc"
