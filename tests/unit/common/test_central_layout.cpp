// SPDX-License-Identifier: GPL-3.0-or-later
#include <QLabel>
#include <QSettings>
#include <QSplitter>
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
    QVBoxLayout column {&window};
    QSplitter splitter {Qt::Horizontal};
    DecodePane left, right;
    QLabel options {"Options"}, controls {"Operating controls"};
    CentralLayout layout {column, splitter, left, right, options, controls};

    Workspace ()
    {
      left.setRole (DecodePane::Role::BandActivity);
      right.setRole (DecodePane::Role::RxFrequency);
      splitter.addWidget (&left);
      splitter.addWidget (&right);
      column.addWidget (&splitter);
      column.addWidget (&options);
      column.addWidget (&controls);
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
  void rowsAllocateExtraHeightToDecodes ()
  {
    Workspace w;
    QCOMPARE (w.splitter.x (), w.controls.x ());
    QCOMPARE (w.splitter.width (), w.controls.width ());
    QCOMPARE (w.controls.y (), w.splitter.geometry ().bottom () + 1 + w.column.spacing ());
    auto const height = w.splitter.height ();
    w.window.resize (w.window.width (), w.window.height () + 100);
    QCOMPARE (w.splitter.height (), height + 100);
    w.layout.setDecodeOptionsVisible (true);
    w.column.activate ();
    QCOMPARE (w.options.y (), w.splitter.geometry ().bottom () + 1 + w.column.spacing ());
    QCOMPARE (w.controls.y (), w.options.geometry ().bottom () + 1 + w.column.spacing ());
    w.layout.setOperatingControlsVisible (false);
    w.column.activate ();
    QVERIFY (w.options.isVisible ());
    QVERIFY (w.controls.isHidden ());
    QLabel banner {"Update available"};
    banner.setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Fixed);
    w.layout.addUpdateBanner (&banner);
    w.column.activate ();
    QVERIFY (banner.isHidden ());
    auto const top = w.splitter.y ();
    banner.show ();
    w.column.activate ();
    QVERIFY (banner.isVisible ());
    QVERIFY (w.splitter.y () > top);
    banner.hide ();
    w.column.activate ();
    QCOMPARE (w.splitter.y (), top);
  }

  void switchingPanesPreservesHistoryAndSelection ()
  {
    Workspace w;
    auto * display = w.right.display ();
    auto * document = display->document ();
    display->setPlainText ("CQ K1ABC FN42\nCQ W1AW FN31");
    display->setTextCursor (document->find ("K1ABC"));
    auto * title = w.left.findChild<QLabel *> ("lh_decodes_title_label");
    auto * headings = w.right.findChild<QLabel *> ("rh_decodes_headings_label");
    QVERIFY (title && headings);
    for (bool menus : {false, true})
      {
        w.layout.setDecodePresentation (menus, menus ? 6 : 1);
        w.layout.setRightDecodeVisible (false);
        QVERIFY (w.right.isHidden ());
        QTRY_COMPARE (w.left.width (), w.splitter.width ());
        QVERIFY (title->isHidden ());
        w.layout.setRightDecodeVisible (true);
        QVERIFY (w.right.isVisible ());
        QCOMPARE (title->isVisible (), menus);
        QCOMPARE (headings->isVisible (), menus);
        QCOMPARE (w.left.layout ()->spacing (), w.right.layout ()->spacing ());
        QCOMPARE (w.right.display (), display);
        QCOMPARE (display->document (), document);
        QCOMPARE (display->toPlainText (), "CQ K1ABC FN42\nCQ W1AW FN31");
        QCOMPARE (display->textCursor ().selectedText (), "K1ABC");
      }
  }

  void restoreExistingSplitterState ()
  {
    Workspace w;
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("layout.ini"), QSettings::IniFormat};
    w.splitter.setSizes ({700, 400});
    auto const sizes = w.splitter.sizes ();
    QVERIFY (sizes.first () > sizes.last ());
    settings.beginGroup ("Common");
    w.layout.saveSplitter (settings);
    QCOMPARE (settings.value ("SplitterState").toByteArray (), w.splitter.saveState ());
    w.splitter.setSizes ({400, 700});
    QVERIFY (w.splitter.sizes () != sizes);
    w.layout.restoreSplitter (settings);
    QCOMPARE (w.splitter.sizes (), sizes);
  }
};

QTEST_MAIN (TestCentralLayout)
#include "test_central_layout.moc"
