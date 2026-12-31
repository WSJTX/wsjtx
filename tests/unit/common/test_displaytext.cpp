#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QPainter>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStandardItemModel>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
#include <QTranslator>
#include <QVBoxLayout>

#include <memory>

#include "commons.h"
#include "Configuration.hpp"
#include "DecodeContextBuilder.hpp"
#include "DecodeOperatingContext.hpp"
#include "DecodeRuleSettings.hpp"
#include "MetaDataRegistry.hpp"
#include "JttyReceiveLine.hpp"
#include "Decoder/decodedtext.h"
#include "logbook/logbook.h"
#include "models/DecodeHighlightingModel.hpp"
#include "tests/ContextMenuTestSupport.hpp"
#include "widgets/JttyMessages.hpp"
#include "widgets/DecodeHighlightingListView.hpp"
#include "widgets/DecodePane.hpp"
#include "widgets/displaytext.h"
#include "widgets/Theme.hpp"

namespace
{
  dec_data_t test_dec_data {};
  int constexpr tone_buffer_size {250};
}

// The transceiver objects linked through wsjt_qt reference globals normally owned by MainWindow.
dec_data_t& dec_data = test_dec_data;
int volatile itone[tone_buffer_size] {};
int volatile icw[tone_buffer_size] {};

extern bool play_MyCall;

float gran ()
{
  return 0.0f;
}

class TestDisplayText final
  : public QObject
{
  Q_OBJECT

  QTemporaryDir directory_;
  QNetworkAccessManager network_;
  std::unique_ptr<QSettings> settings_;
  std::unique_ptr<Configuration> configuration_;

private:
  static QPoint positionWithin (DisplayText const& display, QString const& text)
  {
    auto cursor = display.document ()->find (text);
    cursor.setPosition (cursor.selectionStart () + text.size () / 2);
    return display.cursorRect (cursor).center ();
  }

  static QPoint positionWithinPart (DisplayText const& display, QString const& token,
                                    QString const& part)
  {
    auto cursor = display.document ()->find (token);
    auto const position = cursor.selectionStart () + token.indexOf (part) + part.size () / 2;
    cursor.setPosition (position);
    return display.cursorRect (cursor).center ();
  }

  static bool has_background (DisplayText const& display, QString const& text,
                              QColor const& expected, int occurrence = 0)
  {
    int from {0};
    QTextCursor cursor;
    for (int index = 0; index <= occurrence; ++index)
      {
        cursor = display.document ()->find (text, from, QTextDocument::FindCaseSensitively);
        if (cursor.isNull ()) return false;
        from = cursor.selectionEnd ();
      }
    cursor.setPosition (cursor.selectionStart () + 1);
    auto const brush = cursor.charFormat ().background ();
    return brush.style () != Qt::NoBrush && brush.color () == expected;
  }

  static void sendMouseEvent (DisplayText& display, QEvent::Type type, QPoint const& position,
                              Qt::MouseButton button, Qt::MouseButtons buttons,
                              Qt::KeyboardModifiers modifiers = Qt::NoModifier)
  {
    QMouseEvent event {type, QPointF {position},
                      QPointF {display.viewport ()->mapToGlobal (position)},
                      button, buttons, modifiers};
    QApplication::sendEvent (display.viewport (), &event);
  }

  static void sendClick (DisplayText& display, QPoint const& position)
  {
    sendMouseEvent (display, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton);
    sendMouseEvent (display, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
  }

  static void sendDoubleClick (DisplayText& display, QPoint const& position,
                               Qt::KeyboardModifiers modifiers = Qt::NoModifier)
  {
    sendMouseEvent (display, QEvent::MouseButtonDblClick, position, Qt::LeftButton,
                    Qt::LeftButton, modifiers);
    sendMouseEvent (display, QEvent::MouseButtonRelease, position, Qt::LeftButton,
                    Qt::NoButton, modifiers);
  }

  static void populateForScrolling (DisplayText& display, int count = 80)
  {
    for (int i = 0; i < count; ++i)
      {
        display.insertText (QString {"%1 decode"}.arg (i, 3, 10, QLatin1Char {'0'}));
      }
    QApplication::processEvents ();
  }

  static QString topVisibleLine (DisplayText const& display)
  {
    return display.cursorForPosition (QPoint {1, 1}).block ().text ();
  }

  static QString topVisibleDecode (DisplayText const& display)
  {
    return display.cursorForPosition (QPoint {1, 6}).block ().text ();
  }

  static void addPeriod (DisplayText& display, QString const& period, int count)
  {
    display.new_period ();
    for (int i = 0; i < count; ++i)
      {
        display.insertText (QString {"%1 decode %2"}.arg (period).arg (i, 2, 10, QLatin1Char {'0'}));
      }
    QApplication::processEvents ();
  }

  void createConfiguration (bool decodes_from_top, bool include_wae = false, bool show_countries = false,
                            bool alert_cq = false)
  {
    configuration_.reset ();
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    settings_->setValue ("Configuration/DecodesFromTop", decodes_from_top);
    settings_->setValue ("Configuration/IncludeWAEEntities", include_wae);
    settings_->setValue ("Configuration/AlwaysShowCountryNames", show_countries);
    if (alert_cq)
      {
        settings_->setValue ("Configuration/alert_Enabled", true);
        settings_->setValue ("Configuration/alert_CQ", true);
      }
    if (show_countries)
      {
        auto highlights = DecodeHighlightingModel::default_items ();
        for (auto& highlight : highlights)
          highlight.enabled_ = highlight.type_ == DecodeHighlightingModel::Highlight::CQ;
        settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
      }
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
  }

  bool enableDecodesFromTopInSettings ()
  {
    QDialog * dialog {};
    for (auto * widget : QApplication::topLevelWidgets ())
      {
        auto * candidate = qobject_cast<QDialog *> (widget);
        if (candidate && candidate->findChild<QCheckBox *> ("decodes_from_top_check_box"))
          {
            dialog = candidate;
            break;
          }
      }
    if (!dialog) return false;

    auto * checkbox = dialog->findChild<QCheckBox *> ("decodes_from_top_check_box");
    checkbox->setChecked (true);
    auto ensure_option = [dialog] (char const * object_name, char const * option) {
      if (auto * combo = dialog->findChild<QComboBox *> (object_name);
          combo && combo->currentIndex () < 0)
        {
          combo->addItem (option);
        }
    };
    ensure_option ("sound_input_combo_box", "Test input");
    ensure_option ("sound_input_channel_combo_box", "Mono");
    ensure_option ("sound_output_combo_box", "Test output");

    QTimer dismiss_message;
    dismiss_message.setSingleShot (true);
    connect (&dismiss_message, &QTimer::timeout, [] {
      for (auto * widget : QApplication::topLevelWidgets ())
        {
          if (auto * message = qobject_cast<QMessageBox *> (widget))
            {
              message->accept ();
            }
        }
    });
    dismiss_message.start (1000);
    auto const invoked = QMetaObject::invokeMethod (dialog, "accept", Qt::DirectConnection);
    dismiss_message.stop ();
    return invoked && configuration_->decodes_from_top ();
  }

private slots:
  void decodePanePresentation ()
  {
    class Translator final : public QTranslator
    {
      QString translate (char const * context, char const * source, char const *, int) const override
      {
        return QString {context} == "MainWindow" ? "Translated " + QString {source} : QString {};
      }
    } translator;
    QCoreApplication::installTranslator (&translator);
    auto cleanup = qScopeGuard ([&] { QCoreApplication::removeTranslator (&translator); });
    DecodePane left, right;
    left.setRole (DecodePane::Role::BandActivity);
    right.setRole (DecodePane::Role::RxFrequency);
    auto * title = left.findChild<QLabel *> ("lh_decodes_title_label");
    auto * other = right.findChild<QLabel *> ("rh_decodes_title_label");
    auto * headings = left.findChild<QLabel *> ("lh_decodes_headings_label");
    QVERIFY (title && other && headings);
    QCOMPARE (title->maximumWidth (), 500);
    QCOMPARE (other->maximumWidth (), QWIDGETSIZE_MAX);
    QCOMPARE (title->text (), "Translated Band Activity");
    QCOMPARE (other->accessibleName (), "Translated Rx Frequency decode pane title");
    QCOMPARE (headings->minimumSize (), QSize (300, 20));
    QCOMPARE (headings->indent (), 5);
    QCOMPARE (left.findChild<DisplayText *> ("decodedTextBrowser"), left.display ());
    QCOMPARE (right.findChild<DisplayText *> ("decodedTextBrowser2"), right.display ());
    QCOMPARE (right.display ()->accessibleName (), "Translated Rx Frequency decoded messages");
    left.setTitle ("All Decodes");
    left.setHeadings ("  UTC   Freq   Message  ");
    left.updateAccessibility ();
    QCOMPARE (title->accessibleName (), "All Decodes decode pane title");
    QCOMPARE (headings->accessibleDescription (), "Columns: UTC Freq Message.");
    QCOMPARE (left.display ()->accessibleDescription (),
              "Decoded messages in the All Decodes pane. Columns: UTC Freq Message.");
    left.setHeadings (" ");
    left.updateAccessibility ();
    QCOMPARE (headings->accessibleDescription (), "No column headings are shown.");
    left.setSpacing (1);
    QCOMPARE (left.layout ()->spacing (), 1);
    QCOMPARE (right.layout ()->spacing (), 6);
    QFont font {"Monospace", 16};
    left.setContentFont (font);
    QCOMPARE (left.display ()->contentFont (), font);
    QVERIFY (!headings->styleSheet ().isEmpty ());
  }

  void decodePaneRestoresUserScrollWithoutResumingLiveActivity ()
  {
    DecodePane pane;
    pane.setRole (DecodePane::Role::BandActivity);
    auto& display = *pane.display ();
    display.set_configuration (nullptr, true);
    pane.resize (360, 200);
    pane.show ();
    populateForScrolling (display);
    display.insertText (QString (200, 'W'));
    auto * horizontal = display.horizontalScrollBar ();
    QTRY_VERIFY (horizontal->maximum () > 100);
    horizontal->setSliderDown (true);
    horizontal->setSliderPosition (75);
    horizontal->setSliderDown (false);
    display.verticalScrollBar ()->triggerAction (QAbstractSlider::SliderPageStepSub);
    auto * live = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (live && live->isVisible ());
    auto const parked = topVisibleLine (display);
    display.insertText ("New arrival");
    horizontal->setValue (10);
    pane.restoreHorizontalScroll ();
    QCOMPARE (horizontal->value (), 75);
    QCOMPARE (topVisibleLine (display), parked);
    horizontal->setSliderDown (true);
    horizontal->setSliderPosition (0);
    horizontal->setSliderDown (false);
    horizontal->setValue (30);
    pane.restoreHorizontalScroll ();
    QCOMPARE (horizontal->value (), 30);
    live->setFocus ();
    QCOMPARE (pane.focusWidget (), live);
    QTest::keyClick (live, Qt::Key_Space);
    QVERIFY (live->isHidden ());
    QCOMPARE (pane.focusWidget (), &display);
    QCOMPARE (display.verticalScrollBar ()->value (), display.verticalScrollBar ()->maximum ());
  }

  void decodeSpanHighlightUsesVisiblePayload_data ()
  {
    QTest::addColumn<QString> ("mode");
    QTest::addColumn<QString> ("header");
    QTest::addColumn<QString> ("region");
    QTest::addColumn<QString> ("token");
    QTest::newRow ("digits-also-in-utc") << "JT65" << "0730 -10  0.3 1500 #  "
                                         << "73" << "73";
    QTest::newRow ("jt4-dxcc-crop") << "JT4" << "0730 -10  0.3 1500 $* "
                                    << (QString {"W1AW K1ABC R-10"}.leftJustified (22, ' ') + " d4 ")
                                    << "K1ABC";
    QTest::newRow ("ft8-hidden-ap") << "FT8" << "073000 -10  0.3 1500 ~  "
                                    << (QString {"W1AW <K1ABC> R-10"}.leftJustified (36, ' ') + "? a3")
                                    << "K1ABC";
  }

  void decodeSpanHighlightUsesVisiblePayload ()
  {
    QFETCH (QString, mode);
    QFETCH (QString, header);
    QFETCH (QString, region);
    QFETCH (QString, token);
    DecodedText const decoded {header + region};
    auto const context = DecodeRules::build_context (decoded, {});
    auto line = decoded.string ();
    if (mode == "JT4")
      {
        QVERIFY (line.trimmed ().endsWith ("d4"));
        line = line.left (44) + line.mid (62, 2);
        QVERIFY (!line.contains ("d4"));
      }
    if (mode == "FT8")
      {
        QVERIFY (decoded.isLowConfidence ());
        line = decoded.withoutAnnotations ();
        QVERIFY (!line.contains ('?') && !line.contains ("a3"));
      }
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    QVERIFY (display.displayDecodedText (decoded.withDisplayString (line), "W9XYZ", mode,
                                         mode == "JT4", logbook, "20m"));

    auto const block = display.document ()->firstBlock ();
    auto const formatAt = [&] (int offset) {
      QTextCursor cursor {block};
      cursor.setPosition (block.position () + offset + 1);
      return cursor.charFormat ();
    };
    QCOMPARE (block.text ().mid (1, 2), QString {"73"});
    auto const firstUtcFormat = formatAt (1);
    auto const secondUtcFormat = formatAt (2);
    DecodeRules::HighlightingRule rule;
    rule.id_ = "payload-token";
    rule.pattern_ = token;
    auto const evaluation = DecodeRules::RuleSet {{rule}}.evaluate (context);
    auto const highlighting = DecodeRules::apply_highlighting ({rule}, evaluation);
    QCOMPARE (highlighting.matches_.size (), 1);
    display.highlight_decoded_matches (context.message_, highlighting.matches_);

    QCOMPARE (formatAt (1), firstUtcFormat);
    QCOMPARE (formatAt (2), secondUtcFormat);
    auto const start = header.size () + region.indexOf (token);
    QCOMPARE (block.text ().mid (start, token.size ()), token);
    for (int i = 0; i < token.size (); ++i)
      QCOMPARE (formatAt (start + i).background (), QBrush {Theme::textColors (Theme::Text::Match).background});
  }

  void decodeSpanHighlightRejectsMismatchedPayload ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    auto const formatAt = [&] (QTextBlock const& block, int offset) {
      QTextCursor cursor {block};
      cursor.setPosition (block.position () + offset + 1);
      return cursor.charFormat ();
    };

    DecodedText const decoded {"073000 -10  0.3 1500 ~  CQ K1ABC FN42"};
    QVERIFY (display.displayDecodedText (decoded, "W9XYZ", "FT8", false, logbook, "20m"));
    auto const block = display.document ()->lastBlock ();
    auto const callStart = block.text ().indexOf ("K1ABC");
    auto const before = formatAt (block, callStart);
    display.highlight_decoded_matches ("CQ K1ABC EM12", {{3, 5, HighlightingRules::Color::Orange}});
    for (int i = 0; i < 5; ++i)
      QCOMPARE (formatAt (block, callStart + i), before);

    DecodedText const trailingBracket {"073000 -10  0.3 1500 ~  QRZ DX <W1AW>"};
    QVERIFY (display.displayDecodedText (trailingBracket, "W9XYZ", "FT8", false, logbook, "20m"));
    auto const bracketBlock = display.document ()->lastBlock ();
    auto const bracketCallStart = bracketBlock.text ().indexOf ("W1AW");
    display.highlight_decoded_matches ("QRZ DX W1AW", {{7, 4, HighlightingRules::Color::Orange}});
    QCOMPARE (bracketBlock.text ().mid (bracketCallStart - 1, 6), QString {"<W1AW>"});
    for (int i = -1; i <= 4; ++i)
      QCOMPARE (formatAt (bracketBlock, bracketCallStart + i).background (),
                QBrush {Theme::textColors (Theme::Text::Match).background});
    display.highlight_decoded_sender ("QRZ DX W1AW", 7, 4, Qt::cyan);
    for (int i = -1; i <= 4; ++i)
      QCOMPARE (formatAt (bracketBlock, bracketCallStart + i).background (), QBrush {Qt::cyan});
  }

  void decodeMenuUsesClickedSenderAndCleanPayload ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.resize (800, 300);
    display.show ();
    display.insertText ("selected text");
    auto const standard = ContextMenuTest::open (display, positionWithin (display, "selected"));
    QVERIFY (standard.contains ("&Erase"));
    QVERIFY (standard.join (' ').remove ('&').contains ("Copy"));
    QVERIFY (standard.join (' ').remove ('&').contains ("Select All"));

    DecodedText const cq {"060515 -10  0.3  815 ~  CQ K1ABC FN42"};
    DecodedText const directed {"060530 -12  0.1 1420 ~  W9XYZ G3BBB -05"};
    auto const facts = classifyDecode (cq, "FT8", "20m", logbook);
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT8", true, logbook, "20m", false, false,
                                         false, 0, false, -99, "123 km", false, &facts));
    QVERIFY (display.displayDecodedText (directed, "W1AAA", "FT8", false, logbook));
    display.setTextCursor (display.document ()->find ("selected text"));
    auto const point = positionWithin (display, "CQ");
    QStringList const actions {"Select K1ABC (no Tx)", "", "Copy Callsign", "Copy Grid", "Copy Message", "",
                                "Hide K1ABC", "Manage Filters…", ""};
    QCOMPARE (ContextMenuTest::open (display, point), actions + standard);
    auto * clipboard = QApplication::clipboard ();
    QVERIFY (clipboard);
    ContextMenuTest::open (display, point, "Copy Callsign");
    QCOMPARE (clipboard->text (), QString {"K1ABC"});
    ContextMenuTest::open (display, point, "Copy Grid");
    QCOMPARE (clipboard->text (), QString {"FN42"});
    ContextMenuTest::open (display, point, "Copy Message");
    QCOMPARE (clipboard->text (), QString {"CQ K1ABC FN42"});
    QCOMPARE (display.textCursor ().selectedText (), QString {"selected text"});

    auto const destination = positionWithin (display, "W9XYZ");
    QStringList const noGrid {"Select G3BBB (no Tx)", "", "Copy Callsign", "Copy Message", "",
                                "Hide G3BBB", "Manage Filters…", ""};
    QCOMPARE (ContextMenuTest::open (display, destination, "Copy Callsign"), noGrid + standard);
    QCOMPARE (clipboard->text (), QString {"G3BBB"});
    display.setTextCursor (display.document ()->find ("K1ABC"));
    QCOMPARE (ContextMenuTest::open (display, destination, {}, {}, QContextMenuEvent::Keyboard), actions + standard);
  }

  void decodeMenuSurvivesRowReplacement ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.resize (800, 300);
    display.show ();
    QSignalSpy selections {&display, &DisplayText::selectStationWithoutTx};
    DecodedText const original {"060515 -10  0.3  815 ~  W9XYZ K1ABC FN42"};
    DecodedText const replacement {"060530 -12  0.1 1420 ~  CQ G3BBB IO91"};
    QVERIFY (display.displayDecodedText (original, "W1AAA", "FT8", false, logbook));
    display.insertText ("earlier\n", {}, {}, {}, {}, QTextCursor::Start);
    ContextMenuTest::open (display, positionWithin (display, "W9XYZ"), "Select K1ABC (no Tx)", [&] {
      display.clear ();
      QVERIFY (display.displayDecodedText (replacement, "W1AAA", "FT8", false, logbook));
    });
    QCOMPARE (selections.count (), 1);
    QCOMPARE (selections.first (), QVariantList ({"K1ABC", "FN42", "FT8", 815, -10, original.timeInSeconds ()}));
    display.document ()->setMaximumBlockCount (1);
    ContextMenuTest::open (display, positionWithin (display, "G3BBB"), "Copy Message", [&] {
      QVERIFY (display.displayDecodedText (original, "W1AAA", "FT8", false, logbook));
    });
    QCOMPARE (display.toPlainText (), original.string ());
    QCOMPARE (QApplication::clipboard ()->text (), QString {"CQ G3BBB IO91"});
    QCOMPARE (selections.count (), 1);

    auto * transient = new DisplayText;
    transient->set_configuration (configuration_.get ());
    transient->resize (800, 300);
    transient->show ();
    QVERIFY (transient->displayDecodedText (original, "W1AAA", "FT8", false, logbook));
    auto const labels = ContextMenuTest::open (*transient, positionWithin (*transient, "K1ABC"), {}, [&] {
      delete transient;
      transient = nullptr;
    });
    QVERIFY (labels.contains ("Select K1ABC (no Tx)"));
  }

  void decodeMenuOmitsStationActionsOutsideReceivedRows ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.resize (800, 400);
    display.show ();
    auto const standard = ContextMenuTest::open (display, {20, 20});
    QVERIFY (standard.contains ("&Erase"));
    DecodedText const decoded {"060515 -10  0.3  815 ~  CQ K1ABC FN42"};
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook));
    display.insertText ("prefix ", {}, {}, {}, {}, QTextCursor::Start);
    display.insertText (decoded.string ());
    display.insertLineSpacer ("----- 20m -----");
    display.displayTransmittedText ("CQ W1AAA FN31", "FT8", 1500, false, 15, false);
    for (auto const * line : {".", "999999 -10  0.3  815 ~  CQ K1ABC FN42",
                             "060515  Tx      815 ~  CQ K1ABC FN42", "060515 -10  0.3  815 ~  CQ ... FN42"})
      QVERIFY (display.displayDecodedText (DecodedText {line}, "W1AAA", "FT8", false, logbook));
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook));
    for (auto block = display.document ()->begin (); block != display.document ()->lastBlock (); block = block.next ())
      QCOMPARE (ContextMenuTest::open (display, display.cursorRect (QTextCursor {block}).center ()), standard);
    auto const last = display.cursorRect (QTextCursor {display.document ()->lastBlock ()}).center ();
    QVERIFY (ContextMenuTest::open (display, last).contains ("Copy Callsign"));
    QCOMPARE (ContextMenuTest::open (display, {last.x (), display.viewport ()->height () - 2}), standard);
    QCOMPARE (ContextMenuTest::open (display, {display.viewport ()->width () - 2, last.y ()}), standard);
  }

  void decodeSpanHighlightSurvivesPrependAndPreservesRowColors ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    auto const sheet = qApp->styleSheet ();
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (sheet);
    });
    theme.apply (Theme::Id::Light, font);
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());

    DecodedText const decoded {"060522 -10  0.3  815 ~  CQ K1ABC FN42"};
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    auto const cqBackground = display.document ()->firstBlock ().blockFormat ().background ();
    QVERIFY (cqBackground.style () != Qt::NoBrush);

    // Complete-line prepend when pruned at the block limit preserves both row color and span.
    display.document ()->setMaximumBlockCount (1);
    display.insertText ("pruned prepend\n", {}, {}, {}, {}, QTextCursor::Start);
    QCOMPARE (display.toPlainText (), decoded.string ());
    QCOMPARE (display.document ()->firstBlock ().blockFormat ().background (), cqBackground);
    display.document ()->setMaximumBlockCount (5000);

    // Complete-line prepends keep the displaced row's background and theme refresh intact.
    display.insertText ("plain at top\n", {}, {}, {}, {}, QTextCursor::Start);
    display.displayHoundToBeCalled ("hound at top", true);
    auto const decodedBlock = display.document ()->find (decoded.string ()).block ();
    QVERIFY (decodedBlock.isValid ());
    QCOMPARE (decodedBlock.blockFormat ().background (), cqBackground);
    QVERIFY (display.document ()->firstBlock ().blockFormat ().background ().style () == Qt::NoBrush);

    display.highlight_decoded_matches ("CQ K1ABC FN42", {{3, 5, HighlightingRules::Color::Orange}});
    QVERIFY (has_background (display, "K1ABC", Theme::textColors (Theme::Text::Match).background));
    theme.apply (Theme::Id::Dark, font);
    display.refreshThemeColors ();
    QVERIFY (decodedBlock.blockFormat ().background ().style () != Qt::NoBrush);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QCOMPARE (decodedBlock.blockFormat ().background (), cqBackground);
    QVERIFY (has_background (display, "K1ABC", Theme::textColors (Theme::Text::Match).background));

    // A same-line prefix invalidates the old payload offsets so highlighting does not misfire.
    display.clear ();
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    display.insertText ("prefix ", {}, {}, {}, {}, QTextCursor::Start);
    QCOMPARE (display.toPlainText (), QString {"prefix "} + decoded.string ());
    auto const mergedBlock = display.document ()->firstBlock ();
    QTextCursor callCursor {mergedBlock};
    callCursor.setPosition (mergedBlock.position () + mergedBlock.text ().indexOf ("K1ABC"));
    callCursor.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 5);
    auto const beforePrefixHighlight = callCursor.charFormat ();
    display.highlight_decoded_matches ("CQ K1ABC FN42", {{3, 5, HighlightingRules::Color::Orange}});
    QCOMPARE (callCursor.charFormat (), beforePrefixHighlight);
  }

  void formatDecodedRowClampsNonHeaderPayloadBounds ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DecodedText const placeholder {"."};
    auto const classification = classifyDecode (placeholder, "FT8", "20m", logbook);
    DisplayText::FormatDecodeRowOptions options;
    options.my_call = QStringLiteral ("W1AAA");
    options.mode = QStringLiteral ("FT8");
    auto const formatted = DisplayText::formatDecodedRow (configuration_.get (), placeholder, classification, logbook, options);
    QVERIFY (formatted.payload_start >= 0);
    QVERIFY (formatted.payload_start <= formatted.payload_end);
    QVERIFY (formatted.payload_end <= formatted.text.size ());
  }

  void decodeSpanHighlightCoexistsWithJttyReceiveLine ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());

    JttyReceiveLine jtty;
    JttyReceiveLine::Presentation const presentation {
      0, 1, QDateTime {}, 0.0, 1500, "CQ TEST DE W1AW", -10, false, {}, {}, {}};
    QVERIFY (!jtty.render (*display.document (), presentation, {}, display.contentFont ()).isNull ());
    QVERIFY (display.toPlainText ().contains ("CQ TEST DE W1AW"));
    auto const menu = ContextMenuTest::open (display, positionWithin (display, "W1AW"));
    QVERIFY (menu.contains ("&Erase"));
    QVERIFY (!menu.contains ("Copy Callsign"));

    DecodedText const decoded {"060522 -10  0.3  815 ~  CQ K1ABC FN42"};
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    display.highlight_decoded_matches ("CQ K1ABC FN42", {{3, 5, HighlightingRules::Color::Orange}});
    QVERIFY (has_background (display, "K1ABC", Theme::textColors (Theme::Text::Match).background));

    JttyReceiveLine::Options lowerOptions;
    lowerOptions.lowerCase = true;
    JttyReceiveLine::refresh (*display.document (), lowerOptions, display.contentFont ());
    QVERIFY (display.toPlainText ().contains ("cq test de w1aw"));
    QVERIFY (display.toPlainText ().contains (decoded.string ()));
    display.highlight_decoded_sender ("CQ K1ABC FN42", 3, 5, Qt::cyan);
    QVERIFY (has_background (display, "K1ABC", Qt::cyan));
  }

  void authoredSenderHighlightAffectsOnlyTheNewDecodeAndSurvivesThemeChanges ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    theme.apply (Theme::Id::Light, font);
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet ({});
    });

    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    DecodedText const earlier {"073000 -12  0.3 1500 ~  CQ K1ABC FN42"};
    DecodedText const latest {"073000 -10  0.3 1500 ~  CQ K1ABC FN42"};
    QVERIFY (display.displayDecodedText (earlier, "W9XYZ", "FT8", false, logbook, "20m"));
    QVERIFY (display.displayDecodedText (latest, "W9XYZ", "FT8", false, logbook, "20m"));

    auto const context = DecodeRules::build_context (latest, {});
    QCOMPARE (context.calls_.size (), 1);
    auto const& sender = context.calls_.front ();
    QVERIFY (sender.is_target_);
    auto const earlier_call = display.document ()->find ("K1ABC");
    auto const latest_call = display.document ()->find ("K1ABC", earlier_call);
    auto const latest_grid = display.document ()->find ("FN42", latest_call);
    QVERIFY (!earlier_call.isNull () && !latest_call.isNull () && !latest_grid.isNull ());
    auto const earlier_format = earlier_call.charFormat ();
    auto const grid_format = latest_grid.charFormat ();
    QColor const authored {"#ffe190"};
    display.highlight_decoded_sender (context.message_, sender.call_start_, sender.call_length_, authored);

    QCOMPARE (latest_call.charFormat ().background (), QBrush {authored});
    QCOMPARE (latest_call.charFormat ().foreground (), QBrush {Qt::black});
    QCOMPARE (earlier_call.charFormat (), earlier_format);
    QCOMPARE (latest_grid.charFormat (), grid_format);
    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    QCOMPARE (latest_call.charFormat ().background (), QBrush {QColor {"#1c0000"}});
    QCOMPARE (earlier_call.charFormat ().background ().style (), Qt::NoBrush);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QCOMPARE (latest_call.charFormat ().background (), QBrush {authored});
    QCOMPARE (latest_call.charFormat ().foreground (), QBrush {Qt::black});
    QCOMPARE (earlier_call.charFormat ().background (), earlier_format.background ());
    QCOMPARE (latest_grid.charFormat ().background (), grid_format.background ());

    display.highlight_callsign ("K1ABC", Theme::Text::DxCall, true);
    QCOMPARE (earlier_call.charFormat ().background (), QBrush {Theme::textColors (Theme::Text::DxCall).background});
    QCOMPARE (latest_call.charFormat ().background (), QBrush {authored});
    QCOMPARE (latest_call.charFormat ().foreground (), QBrush {Qt::black});
    QCOMPARE (latest_grid.charFormat ().background (), grid_format.background ());

    display.highlight_callsign ("K1ABC", Qt::cyan, Qt::black, false);
    QCOMPARE (earlier_call.charFormat ().background (), QBrush {Qt::cyan});
    QCOMPARE (latest_call.charFormat ().background (), QBrush {Qt::cyan});
    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QCOMPARE (earlier_call.charFormat ().background (), QBrush {Qt::cyan});
    QCOMPARE (latest_call.charFormat ().background (), QBrush {Qt::cyan});
    QCOMPARE (latest_call.charFormat ().foreground (), QBrush {Qt::black});

    display.highlight_decoded_sender (context.message_, sender.call_start_, sender.call_length_, authored);
    QCOMPARE (latest_call.charFormat ().background (), QBrush {authored});
    display.highlight_callsign ("K1ABC", QColor {}, Qt::blue, false);
    auto check_foreground_only = [&] {
      for (auto const& call : {earlier_call, latest_call})
        {
          QCOMPARE (call.charFormat ().background ().style (), Qt::NoBrush);
          QCOMPARE (call.charFormat ().foreground (), QBrush {Qt::blue});
        }
    };
    check_foreground_only ();
    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    check_foreground_only ();
  }

  void periodHighlightsPreserveEarlierSenderChannels ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    auto const sheet = qApp->styleSheet ();
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (sheet);
    });
    theme.apply (Theme::Id::Light, font);
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    QColor const bg {"#ffe190"}, fg {"#284967"};
    DecodedText const cq {"073000 -12  0.3 1500 ~  CQ K1ABC FN42"};
    for (auto const& colors : {StateColors {bg, {}}, StateColors {{}, fg}, StateColors {bg, fg}})
      {
        QVERIFY (display.displayDecodedText (cq, "W9XYZ", "FT8", false, logbook, "20m"));
        display.highlight_callsign ("K1ABC", Theme::Text::Whitelist, true);
        display.highlight_decoded_sender (cq.payload (), 3, 5, colors.background, colors.foreground);
      }
    DecodedText const report {"073000 -10  0.3 1600 ~  W1AW K1ABC -10"};
    QVERIFY (display.displayDecodedText (report, "W9XYZ", "FT8", false, logbook, "20m"));
    auto check = [&] (Theme::Text role) {
      auto const builtin = Theme::textColors (role);
      QTextCursor call {display.document ()};
      for (int row = 0; row < 4; ++row)
        {
          call = display.document ()->find ("K1ABC", call);
          QVERIFY (!call.isNull ());
          auto const format = call.charFormat ();
          QCOMPARE (format.background ().color (), row == 0 || row == 2 ? bg : builtin.background);
          if (row < 3)
            QCOMPARE (format.foreground ().color (), row == 0 ? Theme::contrastingText (bg) : fg);
        }
    };
    for (auto const role : {Theme::Text::Whitelist, Theme::Text::Worked, Theme::Text::DxCall})
      {
        display.highlight_callsign ("K1ABC", role, true);
        check (role);
      }
    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    display.highlight_callsign ("K1ABC", Theme::Text::Territory, true);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    check (Theme::Text::Territory);
  }

  void hiddenDecodeStillSchedulesItsLegacyCqAlert ()
  {
    extern bool play_CQ;
    QScopedValueRollback<bool> const restore_pending {play_CQ, false};

    createConfiguration (false, false, false, true);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.insertText ("Earlier decode");
    auto const before = display.toPlainText ();
    DecodedText const decoded {"073000 -10  0.3 1500 ~  CQ K1ABC FN42"};
    QVERIFY (!display.displayDecodedText (decoded, "W9XYZ", "FT8", false, logbook, "20m", false, false,
                                          false, 0., false, -99, {}, false, nullptr, false));
    QCOMPARE (display.toPlainText (), before);
    QVERIFY (play_CQ);
  }

  void cqColorOnSignoffDoesNotQueueCqAudio ()
  {
    using Highlight = DecodeHighlightingModel::Highlight;
    extern bool play_CQ;
    QScopedValueRollback<bool> const restore_pending {play_CQ, false};

    createConfiguration (false, false, false, true);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    DisplayText::FormatDecodeRowOptions options;
    options.mode = QStringLiteral ("FT8");
    options.my_call = QStringLiteral ("W9XYZ");
    options.display_dxcc_entity = true;
    options.cq_only = true;
    auto const& settings = configuration_->builtin_decode_rules ();
    auto const cq_name = DecodeHighlightingModel::highlight_name (Highlight::CQ);
    for (auto const& payload : {QStringLiteral ("W1AW K1ABC 73"), QStringLiteral ("W1AW K1ABC RR73"),
                                QStringLiteral ("CQ K1ABC FN42")})
      {
        DecodedText const message {QStringLiteral ("073000 -10  0.3 1500 ~  ") + payload};
        auto const classification = classifyDecode (message, options.mode, QStringLiteral ("20m"), logbook);
        auto const formatted = DisplayText::formatDecodedRow (configuration_.get (), message, classification, logbook, options);
        auto const expect_alert = payload.startsWith (QLatin1String ("CQ "));
        QVERIFY (formatted.cq_row);
        auto const preview = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted}, true, false);
        QCOMPARE (preview.queued.contains (cq_name), expect_alert);
        QVERIFY (display.displayDecodedText (message, options.my_call, options.mode, true, logbook,
                                             QStringLiteral ("20m"), false, true));
        QCOMPARE (play_CQ, expect_alert);
      }
  }

  void previewCoalescesQueuedAlertsAndKeepsMutedMyCall ()
  {
    using Highlight = DecodeHighlightingModel::Highlight;
    DecodeRules::BuiltinRuleSettings settings;
    for (auto const key : {"alert_MyCall", "alert_DXCC", "alert_DXCCOB", "alert_Continent",
                           "alert_CQZOB", "alert_ITUZOB", "alert_Grid", "alert_GridOB"})
      settings.options.insert (QLatin1String (key), true);
    DecodedText const message {QStringLiteral ("073000 -10  0.3 1500 ~  W9XYZ K1ABC FN42")};
    DecodeClassification classification;
    classification.worked.emplace ();
    classification.workedOnBand.emplace ();
    classification.entity.emplace ();
    classification.addHighlights (false);
    DisplayText::FormattedDecodeRow formatted;
    formatted.field_highlighting = true;
    formatted.addressed_to_us = true;

    auto const names = [] (std::initializer_list<Highlight> types) {
      QStringList result;
      for (auto const type : types) result << DecodeHighlightingModel::highlight_name (type);
      return result;
    };
    auto const audible = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted}, true, false);
    QCOMPARE (audible.queued, names ({Highlight::MyCall, Highlight::DXCC, Highlight::Continent, Highlight::Grid}));
    QCOMPARE (audible.coalesced, names ({Highlight::DXCCBand, Highlight::CQZoneBand, Highlight::ITUZoneBand, Highlight::GridBand}));
    auto const muted = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted}, true, true);
    QCOMPARE (muted.queued, names ({Highlight::MyCall}));
    QVERIFY (muted.coalesced.isEmpty ());
    auto const rx = formatted;
    auto const both = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted, &rx}, true, false);
    QCOMPARE (both.queued, audible.queued);
    QCOMPARE (both.coalesced, audible.coalesced);
    formatted.visible_under_cq_only = false;
    auto const rx_only = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted, &rx}, true, false);
    QCOMPARE (rx_only.queued, audible.queued);
    QCOMPARE (rx_only.coalesced, audible.coalesced);
    auto const cq_only = DisplayText::previewDecodeAlerts (settings, message, classification, {&formatted}, true, false);
    QVERIFY (cq_only.queued.isEmpty ());
    QVERIFY (cq_only.coalesced.isEmpty ());
  }

  void decodeSpanHighlightSurvivesBlockTrimming_data ()
  {
    QTest::addColumn<bool> ("fromTop");
    QTest::newRow ("bottom") << false;
    QTest::newRow ("top") << true;
  }

  void decodeSpanHighlightSurvivesBlockTrimming ()
  {
    QFETCH (bool, fromTop);
    createConfiguration (fromTop);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    display.new_period ();
    display.document ()->setMaximumBlockCount (3);
    for (int i = 0; i < 3; ++i)
      display.insertText ("earlier decode with K1ABC and a long appended country and distance description");

    for (auto const * message : {"CQ K1ABC FN42", "CQ K1ABC FN42", "CQ K1ABC", "CQ K1ABC FN42 EXTRA"})
      {
        auto const previous = display.document ()->lastBlock ();
        QTextCursor priorCall {previous};
        priorCall.setPosition (previous.position () + previous.text ().indexOf ("K1ABC"));
        priorCall.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 5);
        auto const priorFormat = priorCall.charFormat ();

        DecodedText decoded {QString {"060522 -10  0.3  815 ~  %1"}.arg (message)};
        QCOMPARE (decoded.message ().trimmed (), QString {message});
        QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
        QCOMPARE (display.document ()->blockCount (), 3);
        auto const current = display.document ()->lastBlock ();
        auto const messageText = QString {message};
        int const callOffset = static_cast<int> (messageText.indexOf ("K1ABC"));
        display.highlight_decoded_matches (messageText, {{callOffset, 5, HighlightingRules::Color::Orange}});

        QTextCursor call {current};
        call.setPosition (current.position () + current.text ().indexOf ("K1ABC"));
        call.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 5);
        QCOMPARE (call.charFormat ().background ().color (),
                  Theme::textColors (Theme::Text::Match).background);
        QVERIFY (previous.isValid ());
        priorCall.setPosition (previous.position () + previous.text ().indexOf ("K1ABC"));
        priorCall.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 5);
        QCOMPARE (priorCall.charFormat (), priorFormat);
      }
  }

  void highVolumePeriodTrimsDecodeSpanWithItsBlock ()
  {
    createConfiguration (true);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    DecodedText const older {"060522 -10  0.3  815 ~  CQ K1ABC FN42"};
    DecodedText const survivor {"060530 -10  0.3  815 ~  CQ W1AW EM12"};
    QVERIFY (display.displayDecodedText (older, "W1AAA", "FT8", false, logbook));
    display.insertLineSpacer ("prior period");
    QVERIFY (display.displayDecodedText (survivor, "W1AAA", "FT8", false, logbook));
    populateForScrolling (display, 4799);
    QCOMPARE (display.document ()->blockCount (), 4802);
    display.new_period ();
    QCOMPARE (display.document ()->maximumBlockCount (), 5000);
    QCOMPARE (display.document ()->blockCount (), 4800);
    auto const first = display.document ()->firstBlock ();
    QCOMPARE (first.text (), survivor.string ());
    display.highlight_decoded_sender (survivor.payload (), 3, 4, Qt::cyan);
    QVERIFY (has_background (display, "W1AW", Qt::cyan));
  }

  void decodeSpanHighlightFollowsItsBlockAcrossOtherInsertions_data ()
  {
    QTest::addColumn<bool> ("orange");
    QTest::newRow ("orange") << true;
    QTest::newRow ("blue") << false;
  }

  void decodeSpanHighlightFollowsItsBlockAcrossOtherInsertions ()
  {
    QFETCH (bool, orange);
    Theme theme {*qApp};
    auto const font = qApp->font ();
    theme.apply (Theme::Id::Light, font);
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet ({});
    });

    createConfiguration (true);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    QString const message {"CQ K1ABC FN42"};
    DecodedText decoded {QString {"060522 -10  0.3  815 ~  %1"}.arg (message)};
    QCOMPARE (decoded.message ().trimmed (), message);
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    display.displayHoundToBeCalled (message + " -- queued callers with additional station and country information", true);
    display.insertText (message);
    auto const lastBlock = display.document ()->lastBlock ();
    QTextCursor other {lastBlock};
    other.movePosition (QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    auto const otherFormat = other.charFormat ();

    auto const color = orange ? HighlightingRules::Color::Orange : HighlightingRules::Color::Blue;
    auto const role = orange ? Theme::Text::Match : Theme::Text::GridMatch;
    display.highlight_decoded_matches (message, {{3, 5, color}});
    auto const decodedBlock = display.document ()->find (decoded.string ()).block ();
    QVERIFY (decodedBlock.isValid ());
    QTextCursor call {decodedBlock};
    call.setPosition (decodedBlock.position () + decodedBlock.text ().indexOf ("K1ABC"));
    call.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 5);
    QCOMPARE (call.charFormat ().background (), QBrush {Theme::textColors (role).background});
    QCOMPARE (other.charFormat (), otherFormat);
    for (auto const id : {Theme::Id::NightRed, Theme::Id::ColorblindSafe, Theme::Id::Light})
      {
        theme.apply (id, font);
        display.refreshThemeColors ();
        auto const colors = Theme::textColors (role, id);
        QCOMPARE (call.charFormat ().background (), QBrush {colors.background});
        QCOMPARE (call.charFormat ().foreground (), QBrush {colors.foreground});
        QCOMPARE (other.charFormat ().background ().style (), Qt::NoBrush);
      }
  }

  void decodeSpanHighlightDoesNotRetargetAfterClearOrEviction_data ()
  {
    QTest::addColumn<QString> ("reset");
    QTest::newRow ("clear") << QString {"clear"};
    QTest::newRow ("erase") << QString {"erase"};
    QTest::newRow ("eviction") << QString {"eviction"};
  }

  void decodeSpanHighlightDoesNotRetargetAfterClearOrEviction ()
  {
    QFETCH (QString, reset);
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.document ()->setMaximumBlockCount (2);
    QString const message {"CQ K1ABC FN42"};
    DecodedText decoded {QString {"060522 -10  0.3  815 ~  %1"}.arg (message)};
    QCOMPARE (decoded.message ().trimmed (), message);
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    if (reset == "clear") display.clear ();
    else if (reset == "erase") display.erase ();
    else
      {
        display.insertText ("replacement line");
        display.insertText ("another replacement line");
      }
    display.insertText (message);
    auto const block = display.document ()->lastBlock ();
    QTextCursor call {block};
    call.movePosition (QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    auto const original = call.charFormat ();
    display.highlight_decoded_matches (message, {{3, 5, HighlightingRules::Color::Orange}});
    QCOMPARE (call.charFormat (), original);
  }

  void workedFactsRespectSharedMatchingOptions_data ()
  {
    QTest::addColumn<bool> ("byMode");
    QTest::addColumn<bool> ("includeWae");
    for (bool byMode : {false, true})
      for (bool includeWae : {false, true})
        QTest::newRow (qPrintable (QString {"mode-%1-wae-%2"}.arg (byMode).arg (includeWae)))
          << byMode << includeWae;
  }

  void workedFactsRespectSharedMatchingOptions ()
  {
    QFETCH (bool, byMode);
    QFETCH (bool, includeWae);
    createConfiguration (false, includeWae);
    configuration_.reset ();
    settings_->setValue ("Configuration/HighlightByMode", byMode);
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    LogBook logbook {&configuration_->history_settings ()};
    QSignalSpy loaded {&logbook, &LogBook::finished_loading};
    QTRY_VERIFY (!loaded.isEmpty ());
    QVERIFY (logbook.add ("TA2ABC", "KN40", "20m", "FT8", QByteArray {}));

    auto const sameCall = classifyDecode (DecodedText {"060522 -10  0.3  815 ~ CQ TA2ABC KN40"},
                                           "FT4", "20m", logbook);
    QVERIFY (sameCall.workedOnBand);
    QCOMPARE (sameCall.workedOnBand->call, !byMode);
    auto const otherEntity = classifyDecode (DecodedText {"060522 -10  0.3  815 ~ CQ TA1ABC KN40"},
                                              "FT4", "20m", logbook);
    QVERIFY (otherEntity.worked);
    QCOMPARE (otherEntity.worked->entity, !byMode && !includeWae);
  }

  void japaneseCatalogPreservesDecodeFacts ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    QSignalSpy loaded {&logbook, &LogBook::finished_loading};
    QTRY_VERIFY (!loaded.isEmpty ());
    DecodedText cq {"060522 -10  0.3  815 ~ CQ TA2ABC KN40"};
    auto const original = classifyDecode (cq, "FT4", "20m", logbook);
    QTranslator translator;
    QVERIFY (translator.load (QString::fromUtf8 (WSJT_JAPANESE_QM)));
    QCoreApplication::installTranslator (&translator);
    QVERIFY (DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::DXCC) != "New DXCC");
    auto const translated = classifyDecode (cq, "FT4", "20m", logbook);
    QCOMPARE (translated.sender, original.sender);
    QCOMPARE (translated.grid, original.grid);
    QVERIFY (translated.highlights == original.highlights);
    QCOMPARE (translated.worked->entity, original.worked->entity);
    QCOMPARE (translated.workedOnBand->call, original.workedOnBand->call);
    DisplayText display;
    display.set_configuration (configuration_.get ());
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m",
                                         false, false, false, 0.0, false, -99, {}, false, &translated));
    auto const withFacts = display.toPlainText ();
    display.clear ();
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m"));
    QCOMPARE (display.toPlainText (), withFacts);
    QCoreApplication::removeTranslator (&translator);
  }

  void classificationUsesIdentityAndHasNoWidgetHistory ()
  {
    class Translator final : public QTranslator
    {
      QString translate (char const *, char const * source, char const *, int) const override
      {
        return QString {source}.startsWith ("New ") ? QStringLiteral ("Duplicate translated label") : QString {};
      }
    } translator;
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    DecodedText cq {"060522 -10  0.3  815 ~ CQ TA2ABC KN40"};
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m"));
    auto const facts = classifyDecode (cq, "FT4", "20m", logbook);
    QVERIFY (facts.worked);
    auto const original = display.toPlainText ();
    QCoreApplication::installTranslator (&translator);
    QCOMPARE (DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::DXCC),
              QStringLiteral ("Duplicate translated label"));
    display.clear ();
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m"));
    auto const translated = classifyDecode (cq, "FT4", "20m", logbook);
    QVERIFY (translated.highlights == facts.highlights);
    QCOMPARE (translated.sender, facts.sender);
    QCOMPARE (translated.grid, facts.grid);
    QCOMPARE (translated.worked->entity, facts.worked->entity);
    QCOMPARE (translated.workedOnBand->call, facts.workedOnBand->call);
    QCOMPARE (display.toPlainText (), original);
    DecodedText reply {"060522 -10  0.3  815 ~ W1AAA TA2ABC -10"};
    QVERIFY (!display.displayDecodedText (reply, "W1AAA", "FT4", true, logbook, "20m", false, true));
    auto const missing = classifyDecode (DecodedText {"."}, "FT4", "20m", logbook);
    QVERIFY (!missing.worked);
    QVERIFY (!missing.workedOnBand);
    QVERIFY (missing.highlights.empty ());
    QVERIFY (missing.sender.isEmpty ());
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", false, logbook, "20m"));
    display.clear ();
    DecodedText collision {"060522 -10  0.3  815 ~ <TA1ABCD> TA1ABC -10"};
    QVERIFY (display.displayDecodedText (collision, "TA1ABC", "FT8", true, logbook, "20m"));
    auto const transmitted = DecodeHighlightingModel::resolve_colors (
      configuration_->decode_highlighting ().items (), {DecodeHighlightingModel::Highlight::Tx}, {}, {});
    QCOMPARE (display.document ()->firstBlock ().blockFormat ().background ().color (), transmitted.background_);
    QCoreApplication::removeTranslator (&translator);
  }

  void workedStatusDoesNotFollowWinningHighlight ()
  {
    createConfiguration (false);
    configuration_.reset ();
    auto highlights = DecodeHighlightingModel::default_items ();
    for (auto& highlight : highlights)
      highlight.enabled_ = highlight.type_ == DecodeHighlightingModel::Highlight::DXCC
        || highlight.type_ == DecodeHighlightingModel::Highlight::CQ;
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    LogBook logbook {&configuration_->history_settings ()};
    QSignalSpy loaded {&logbook, &LogBook::finished_loading};
    QTRY_VERIFY (!loaded.isEmpty ());
    DisplayText display;
    display.set_configuration (configuration_.get ());
    DecodedText cq {"060522 -10  0.3  815 ~ CQ TA2ABC KN40"};
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m"));
    auto facts = classifyDecode (cq, "FT4", "20m", logbook);
    auto priority = [&] {
      return DecodeHighlightingModel::resolve_colors (highlights, facts.highlights, {}, {}).type_;
    };
    QVERIFY (priority () == DecodeHighlightingModel::Highlight::DXCC);
    QVERIFY (facts.workedOnBand);
    QVERIFY (!facts.workedOnBand->call);
    QVERIFY (logbook.add ("TA2ABC", "KN40", "20m", "FT4", QByteArray {}));
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "20m"));
    facts = classifyDecode (cq, "FT4", "20m", logbook);
    QVERIFY (priority () == DecodeHighlightingModel::Highlight::CQ);
    QVERIFY (facts.workedOnBand->call);
    QVERIFY (display.displayDecodedText (cq, "W1AAA", "FT4", true, logbook, "40m"));
    facts = classifyDecode (cq, "FT4", "40m", logbook);
    QVERIFY (!facts.workedOnBand->call);
    facts = classifyDecode (cq, "FT4", "", logbook);
    QVERIFY (!facts.workedOnBand);
  }

  void initTestCase ()
  {
    register_types ();
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setApplicationName ("test_displaytext");
    QVERIFY (directory_.isValid ());
    QDir data_dir {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)};
    QVERIFY (QDir {}.mkpath (data_dir.path ()));
    QFile countries {data_dir.filePath ("cty.dat")};
    QVERIFY (countries.open (QIODevice::WriteOnly | QIODevice::Text));
    QByteArray const contents {
      "Asiatic Turkey:20:39:AS:39:-35:-3:TA\nTA;\n"
      "European Turkey:20:39:EU:41:-28:-3:*TA1\nTA1;\n"
      "Asiatic Russia:17:30:AS:55:-80:-6:UA9\nUA9;\n"};
    QCOMPARE (countries.write (contents), qint64 {contents.size ()});
  }

  void cleanupTestCase ()
  {
    configuration_.reset ();
    QFile::remove (QDir {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)}.filePath ("cty.dat"));
  }

  void cqOnlyAcceptsDirectionalQrz ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    DecodedText const qrz {"060522 -10  0.3  815 ~  QRZ DX K1ABC"};
    DecodedText const directed {"060522 -10  0.3  815 ~  W1QRZ K1ABC -10"};
    QVERIFY (display.displayDecodedText (qrz, "W1AAA", "FT8", false, logbook, "20m", false, true));
    QVERIFY (!display.displayDecodedText (directed, "W1AAA", "FT8", false, logbook, "20m", false, true));
  }

  void countryLabelsRespectEntityView_data ()
  {
    QTest::addColumn<bool> ("include_wae");
    QTest::addColumn<bool> ("cq");
    QTest::addColumn<bool> ("principal_prefix");
    QTest::addColumn<QString> ("call");
    QTest::addColumn<QString> ("expected");
    for (bool include_wae : {false, true})
      for (bool cq : {false, true})
        for (bool principal_prefix : {false, true})
          for (auto const * call : {"TA1ABC", "TA2ABC", "UA9ABC"})
            {
              bool const european_turkey = QString {call}.startsWith ("TA1");
              bool const russia = QString {call}.startsWith ("UA9");
              QString const expected = principal_prefix
                ? (russia ? "UA9" : include_wae && european_turkey ? "TA1" : "TA")
                : (russia ? "AS Russia" : !include_wae ? "Turkey" : european_turkey ? "EU Turkey" : "AS Turkey");
              auto const row = QString {"%1-%2-%3-%4"}.arg (include_wae ? "WAE" : "DXCC")
                .arg (cq ? "CQ" : "reply").arg (principal_prefix ? "prefix" : "name").arg (call);
              QTest::newRow (qPrintable (row)) << include_wae << cq << principal_prefix << QString {call} << expected;
            }
  }

  void countryLabelsRespectEntityView ()
  {
    QFETCH (bool, include_wae);
    QFETCH (bool, cq);
    QFETCH (bool, principal_prefix);
    QFETCH (QString, call);
    QFETCH (QString, expected);
    createConfiguration (false, include_wae, true);
    LogBook logbook {&configuration_->history_settings ()};
    DecodedText decoded {QString {"060522 -10  0.3  815 ~ %1 %2 %3"}
      .arg (cq ? "CQ" : "W1AAA").arg (call).arg (cq ? "KN40" : "-10")};
    QString sender;
    QString grid;
    decoded.deCallAndGrid (sender, grid);
    QCOMPARE (sender, call);

    DisplayText display;
    display.set_configuration (configuration_.get ());
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", true, logbook, "20m", principal_prefix));
    auto const rendered = display.toPlainText ();
    QVERIFY (rendered.startsWith (decoded.string ()));
    QCOMPARE (rendered.mid (decoded.string ().size ()).trimmed (), expected);
  }

  void separator_paints_both_colors_without_leaking ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    DisplayText display;
    theme.apply (Theme::Id::Dark, font);
    display.insertLineSpacer ("JTTY review");
    auto const expected = Theme::textColors (Theme::Text::Separator, Theme::Id::Dark);
    theme.apply (Theme::Id::Light, font);
    qApp->setStyleSheet ({});
    auto const separator = display.document ()->firstBlock ();
    QCOMPARE (separator.text (), QString {"JTTY review"});
    QCOMPARE (separator.blockFormat ().background (), QBrush {expected.background});
    QCOMPARE (separator.begin ().fragment ().charFormat ().foreground (), QBrush {expected.foreground});

    display.insertText ("Ordinary decode");
    auto const ordinary = display.document ()->lastBlock ();
    QCOMPARE (ordinary.blockFormat ().background ().style (), Qt::NoBrush);
    QCOMPARE (ordinary.begin ().fragment ().charFormat ().foreground ().style (), Qt::NoBrush);
  }

  void themeSwitchRepaintsDecodeHistoryAndRestoresAuthoredColors ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    theme.apply (Theme::Id::Light, font);
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet ({});
    });

    using Model = DecodeHighlightingModel;
    auto const factory_rule = Model::resolve_colors (Model::default_items (), {Model::Highlight::CQ}, {}, {});
    DisplayText display;
    display.insertStyledText ("CQ K1ABC FN42", Model::presentation (factory_rule));
    display.highlight_callsign ("K1ABC", Qt::cyan, Qt::black, false);
    display.insertText ("Custom highlight", Qt::magenta, Qt::black);
    display.insertText ("Plain decode");
    display.insertLineSpacer ("Period boundary");
    auto const chosen = display.document ()->find ("Custom");
    QVERIFY (!chosen.isNull ());
    display.setTextCursor (chosen);
    auto const position = chosen.position ();
    auto const anchor = chosen.anchor ();
    auto const original_text = display.toPlainText ();

    auto const check = [&] (QColor const& cq, QColor const& callsign, QColor const& custom) {
      auto const first = display.document ()->firstBlock ();
      QCOMPARE (first.blockFormat ().background (), QBrush {cq});
      QCOMPARE (first.next ().blockFormat ().background (), QBrush {custom});
      QCOMPARE (first.next ().next ().blockFormat ().background ().style (), Qt::NoBrush);
      QVERIFY (has_background (display, "K1ABC", callsign));
      QCOMPARE (display.toPlainText (), original_text);
      QCOMPARE (display.textCursor ().position (), position);
      QCOMPARE (display.textCursor ().anchor (), anchor);
    };

    for (auto id : {Theme::Id::Dark, Theme::Id::Light})
      {
        theme.apply (id, font);
        display.refreshThemeColors ();
        DisplayText fresh;
        fresh.insertLineSpacer ("Period boundary");
        auto const old_row = display.document ()->lastBlock ();
        auto const new_row = fresh.document ()->firstBlock ();
        auto const expected = Theme::textColors (Theme::Text::Separator, id);
        QCOMPARE (old_row.text (), new_row.text ());
        QCOMPARE (old_row.blockFormat ().background (), QBrush {expected.background});
        QCOMPARE (old_row.blockFormat ().background (), new_row.blockFormat ().background ());
        QCOMPARE (old_row.begin ().fragment ().charFormat ().foreground (), QBrush {expected.foreground});
        QCOMPARE (old_row.begin ().fragment ().charFormat ().foreground (),
                  new_row.begin ().fragment ().charFormat ().foreground ());
        check (factory_rule.background_, Qt::cyan, Qt::magenta);
      }

    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    check (QColor {"#0c0000"}, QColor {"#1c0000"}, QColor {"#1c0000"});
    theme.apply (Theme::Id::ColorblindSafe, font);
    display.refreshThemeColors ();
    check (QColor {"#009e73"}, Qt::cyan, Qt::magenta);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    check (factory_rule.background_, Qt::cyan, Qt::magenta);
  }

  void jttyTransmitEchoKeepsThemeColorsWhenRewritten ()
  {
    Theme theme {*qApp};
    auto const font = qApp->font ();
    theme.apply (Theme::Id::Light, font);
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet ({});
    });

    DisplayText display;
    JttyReceiveLine sent;
    Theme::TextStyle const style {{Qt::yellow, Qt::black}, Theme::Text::Transmitted};
    JttyReceiveLine::Presentation const presentation {
      0, 1, QDateTime {}, 0.0, 1500, "CQ TEST", -10, true, {}, {},
      [style] {
        QTextCharFormat format;
        DisplayText::setThemeSpanFormat (format, style);
        return format;
      }};
    QVERIFY (!sent.render (*display.document (), presentation, {}, display.contentFont ()).isNull ());
    QVERIFY (has_background (display, "CQ TEST", Qt::yellow));
    QCOMPARE (display.document ()->firstBlock ().blockFormat ().background ().style (), Qt::NoBrush);

    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    QVERIFY (has_background (display, "CQ TEST", QColor {"#200000"}));
    JttyReceiveLine::refresh (*display.document (), {true}, display.contentFont ());
    QVERIFY (has_background (display, "cq test", QColor {"#200000"}));

    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QVERIFY (has_background (display, "cq test", Qt::yellow));
  }

  void highlight_preview_and_pane_agree_on_foreground_data ()
  {
    QTest::addColumn<QColor> ("background");
    QTest::addColumn<QColor> ("configured");
    QTest::addColumn<QColor> ("expected");
    QTest::newRow ("opaque") << QColor {Qt::yellow} << QColor {} << QColor {Qt::black};
    QTest::newRow ("explicit") << QColor {Qt::yellow} << QColor {Qt::white} << QColor {Qt::white};
    QTest::newRow ("translucent") << QColor {255, 255, 0, 128} << QColor {} << QColor {};
  }

  void highlight_preview_and_pane_agree_on_foreground ()
  {
    QFETCH (QColor, background);
    QFETCH (QColor, configured);
    QFETCH (QColor, expected);
    DisplayText display;
    auto palette = display.palette ();
    palette.setColor (QPalette::Text, Qt::white);
    display.setPalette (palette);
    display.insertText ("Transmitted", background, configured);
    auto const text = display.document ()->firstBlock ();
    QCOMPARE (text.blockFormat ().background (), QBrush {background});
    QCOMPARE (text.begin ().fragment ().charFormat ().foreground (), expected.isValid () ? QBrush {expected} : QBrush {});

    QStandardItemModel model {1, 1};
    auto const index = model.index (0, 0);
    model.setData (index, QStringLiteral ("Transmitted"));
    model.setData (index, QBrush {background}, Qt::BackgroundRole);
    auto const initial = configured.isValid () ? QVariant::fromValue (QBrush {configured}) : QVariant {};
    model.setData (index, initial, Qt::ForegroundRole);
    DecodeHighlightingListView preview;
    preview.setModel (&model);
    QStyleOptionViewItem option;
    option.initFrom (&preview);
    option.rect = QRect {0, 0, 160, 25};
    option.palette = palette;
    auto const paint = [&] {
      QImage image {option.rect.size (), QImage::Format_ARGB32_Premultiplied};
      image.fill (QColor {"#181818"});
      QPainter painter {&image};
      preview.itemDelegate ()->paint (&painter, option, index);
      painter.end ();
      return image;
    };
    auto const rendered = paint ();
    QCOMPARE (index.data (Qt::ForegroundRole), initial);
    model.setData (index, QBrush {expected.isValid () ? expected : Qt::white}, Qt::ForegroundRole);
    QCOMPARE (rendered, paint ());
    QCOMPARE (Theme::textColors (Theme::Text::Transmitted, {background, configured}).foreground, expected);
  }

  void jttyTransmitHighlightDoesNotLeakIntoNewLines_data ()
  {
    QTest::addColumn<QString> ("message");
    QTest::newRow ("single line") << QString {"CQ TEST"};
    QTest::newRow ("multiple lines") << QString {"CQ TEST\nSECOND LINE"};
    QTest::newRow ("wrapped line") << QString (90, QLatin1Char {'A'});
  }

  void jttyTransmitHighlightDoesNotLeakIntoNewLines ()
  {
    QFETCH (QString, message);
    DisplayText display;
    JttyReceiveLine sent;
    JttyReceiveLine::Presentation const presentation {
      0, 1, QDateTime {}, 0.0, 1500, message, -10, true, Qt::yellow, Qt::black};
    auto const cursor = sent.render (*display.document (), presentation, {}, display.contentFont ());
    QVERIFY (!cursor.isNull ());
    display.setTextCursor (cursor);
    auto const transmitted = display.document ()->toPlainText ();

    display.insertText ("FT8 received message", Qt::green);
    auto received = display.document ()->lastBlock ();
    QCOMPARE (received.blockFormat ().background (), QBrush {Qt::green});
    QCOMPARE (received.charFormat ().background ().style (), Qt::NoBrush);
    for (auto fragment = received.begin (); !fragment.atEnd (); ++fragment)
      {
        QCOMPARE (fragment.fragment ().charFormat ().background ().style (), Qt::NoBrush);
      }

    display.insertText ("Another FT8 received message");
    received = display.document ()->lastBlock ();
    QCOMPARE (received.blockFormat ().background ().style (), Qt::NoBrush);
    QCOMPARE (received.charFormat ().background ().style (), Qt::NoBrush);
    QVERIFY (display.toPlainText ().startsWith (transmitted + '\n'));
    QTextCursor sent_text {display.document ()};
    sent_text.movePosition (QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    QCOMPARE (sent_text.charFormat ().background (), QBrush {Qt::yellow});
    QCOMPARE (sent_text.charFormat ().foreground (), QBrush {Qt::black});
  }

  void insertionDoesNotRetargetDoubleClick ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("K1ABC intended decode");
    display.show ();
    QApplication::processEvents ();

    auto const position = positionWithin (display, "K1ABC");
    QCOMPARE (display.cursorForPosition (position).block ().text (), QString {"K1ABC intended decode"});

    QString selected_line;
    QString selected_word;
    Qt::KeyboardModifiers selected_modifiers;
    int selection_count {0};
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const& line, QString const& word, Qt::KeyboardModifiers modifiers) {
               selected_line = line;
               selected_word = word;
               selected_modifiers = modifiers;
               ++selection_count;
             });

    sendClick (display, position);
    display.insertText ("K9XYZ newest decode");

    QCOMPARE (display.textCursor ().block ().text (), QString {"K9XYZ newest decode"});
    QCOMPARE (display.cursorForPosition (position).block ().text (), QString {"K1ABC intended decode"});

    sendDoubleClick (display, position, Qt::ControlModifier);

    QCOMPARE (selection_count, 1);
    QCOMPARE (selected_line, QString {"K1ABC intended decode"});
    QCOMPARE (selected_word, QString {"K1ABC"});
    QCOMPARE (selected_modifiers, Qt::KeyboardModifiers {Qt::ControlModifier});
  }

  void movedContentKeepsFirstPressedTarget ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("K1ABC intended decode");
    display.show ();
    QApplication::processEvents ();

    auto const position = positionWithin (display, "K1ABC");
    QString selected_line;
    QString selected_word;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const& line, QString const& word, Qt::KeyboardModifiers) {
               selected_line = line;
               selected_word = word;
             });

    sendClick (display, position);
    QTextCursor insertion {display.document ()};
    insertion.insertText ("K9XYZ inserted above\n");
    QApplication::processEvents ();

    QCOMPARE (display.cursorForPosition (position).block ().text (), QString {"K9XYZ inserted above"});

    sendDoubleClick (display, position);

    QCOMPARE (selected_line, QString {"K1ABC intended decode"});
    QCOMPARE (selected_word, QString {"K1ABC"});
  }

  void doubleClickWithoutPressUsesEventPosition ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("N0CALL direct target");
    display.show ();
    QApplication::processEvents ();

    auto const position = positionWithin (display, "N0CALL");
    QString selected_line;
    QString selected_word;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const& line, QString const& word, Qt::KeyboardModifiers) {
               selected_line = line;
               selected_word = word;
             });

    sendDoubleClick (display, position);

    QCOMPARE (selected_line, QString {"N0CALL direct target"});
    QCOMPARE (selected_word, QString {"N0CALL"});
  }

  void doubleClickSelectsQtWordsWithinSlashedCallsigns ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("N0LL/P\nVE3/W1AW\nW1AW/QRP\nN0LL/P N0LL/M");
    display.show ();
    QApplication::processEvents ();

    QString selected_word;
    QString clicked_token;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const&, QString const& word, Qt::KeyboardModifiers,
                  QString const& token) {
               selected_word = word;
               clicked_token = token;
             });

    sendDoubleClick (display, positionWithinPart (display, "N0LL/P", "N0LL"));
    QCOMPARE (selected_word, QString {"N0LL"});
    QCOMPARE (clicked_token, QString {"N0LL/P"});
    sendDoubleClick (display, positionWithinPart (display, "N0LL/P", "P"));
    QCOMPARE (selected_word, QString {"P"});
    QCOMPARE (clicked_token, QString {"N0LL/P"});

    sendDoubleClick (display, positionWithinPart (display, "VE3/W1AW", "VE3"));
    QCOMPARE (selected_word, QString {"VE3"});
    QCOMPARE (clicked_token, QString {"VE3/W1AW"});
    sendDoubleClick (display, positionWithinPart (display, "VE3/W1AW", "W1AW"));
    QCOMPARE (selected_word, QString {"W1AW"});
    QCOMPARE (clicked_token, QString {"VE3/W1AW"});

    sendDoubleClick (display, positionWithinPart (display, "W1AW/QRP", "W1AW"));
    QCOMPARE (selected_word, QString {"W1AW"});
    QCOMPARE (clicked_token, QString {"W1AW/QRP"});
    sendDoubleClick (display, positionWithinPart (display, "W1AW/QRP", "QRP"));
    QCOMPARE (selected_word, QString {"QRP"});
    QCOMPARE (clicked_token, QString {"W1AW/QRP"});

    sendDoubleClick (display, positionWithinPart (display, "N0LL/M", "N0LL"));
    QCOMPARE (selected_word, QString {"N0LL"});
    QCOMPARE (clicked_token, QString {"N0LL/M"});
  }

  void jttyClickTrimsAttachedChatPunctuation ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("(N0LL/P),: VE3/W1AW; W1AW/QRP. K1ABC, W9XYZ");
    display.show ();
    QApplication::processEvents ();

    QString clicked_token;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const&, QString const&, Qt::KeyboardModifiers,
                  QString const& token) { clicked_token = token; });

    sendDoubleClick (display, positionWithinPart (display, "(N0LL/P),:", "N0LL"));
    QCOMPARE (clicked_token, QString {"(N0LL/P),:"});
    QCOMPARE (Jtty::trimJttyChatPunctuation (clicked_token), QString {"N0LL/P"});

    sendDoubleClick (display, positionWithinPart (display, "VE3/W1AW;", "VE3"));
    QCOMPARE (Jtty::trimJttyChatPunctuation (clicked_token), QString {"VE3/W1AW"});

    sendDoubleClick (display, positionWithinPart (display, "W1AW/QRP.", "QRP"));
    QCOMPARE (Jtty::trimJttyChatPunctuation (clicked_token), QString {"W1AW/QRP"});

    sendDoubleClick (display, positionWithinPart (display, "K1ABC,", "K1ABC"));
    QCOMPARE (Jtty::trimJttyChatPunctuation (clicked_token), QString {"K1ABC"});

    sendDoubleClick (display, positionWithin (display, "W9XYZ"));
    QCOMPARE (clicked_token, QString {"W9XYZ"});
    QCOMPARE (Jtty::trimJttyChatPunctuation (clicked_token), QString {"W9XYZ"});
  }

  void standardDecodeClickKeepsExistingWordSelection ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("CQ K1ABC FN42");
    display.show ();
    QApplication::processEvents ();

    QString selected_word;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const&, QString const& word, Qt::KeyboardModifiers) {
               selected_word = word;
             });

    sendDoubleClick (display, positionWithin (display, "K1ABC"));

    QCOMPARE (selected_word, QString {"K1ABC"});
  }

  void eraseCancelsCapturedTarget ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("K1ABC stale target");
    display.show ();
    QApplication::processEvents ();

    auto const stale_position = positionWithin (display, "K1ABC");
    int selection_count {0};
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const&, QString const&, Qt::KeyboardModifiers) {
               ++selection_count;
             });

    sendClick (display, stale_position);
    display.erase ();
    display.insertText ("K9XYZ replacement target");
    QApplication::processEvents ();

    sendDoubleClick (display, positionWithin (display, "K9XYZ"));

    QCOMPARE (selection_count, 0);
  }

  void canceledDoubleClickRestoresDirectFallback ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("K1ABC stale target");
    display.show ();
    QApplication::processEvents ();

    auto const stale_position = positionWithin (display, "K1ABC");
    QString selected_line;
    QString selected_word;
    int selection_count {0};
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const& line, QString const& word, Qt::KeyboardModifiers) {
               selected_line = line;
               selected_word = word;
               ++selection_count;
             });

    sendClick (display, stale_position);
    display.clear ();
    display.insertText ("K9XYZ replacement target");
    QApplication::processEvents ();
    auto const replacement_position = positionWithin (display, "K9XYZ");

    sendDoubleClick (display, replacement_position);
    QCOMPARE (selection_count, 0);

    sendDoubleClick (display, replacement_position);
    QCOMPARE (selection_count, 1);
    QCOMPARE (selected_line, QString {"K9XYZ replacement target"});
    QCOMPARE (selected_word, QString {"K9XYZ"});
  }

  void pressAfterClearCapturesReplacement ()
  {
    DisplayText display;
    display.resize (640, 240);
    display.insertText ("K1ABC stale target");
    display.show ();
    QApplication::processEvents ();

    auto const stale_position = positionWithin (display, "K1ABC");
    QString selected_line;
    QString selected_word;
    connect (&display, &DisplayText::selectCallsign,
             [&] (QString const& line, QString const& word, Qt::KeyboardModifiers) {
               selected_line = line;
               selected_word = word;
             });

    sendClick (display, stale_position);
    display.clear ();
    display.insertText ("K9XYZ replacement target");
    QApplication::processEvents ();
    auto const replacement_position = positionWithin (display, "K9XYZ");

    sendClick (display, replacement_position);
    sendDoubleClick (display, replacement_position);

    QCOMPARE (selected_line, QString {"K9XYZ replacement target"});
    QCOMPARE (selected_word, QString {"K9XYZ"});
  }

  void stickyScrollPreservesParkedContent ()
  {
    DisplayText display;
    display.set_configuration (nullptr);
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    QCOMPARE (scroll_bar->value (), scroll_bar->maximum ());

    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();
    QVERIFY (scroll_bar->value () < scroll_bar->maximum ());
    QVERIFY (return_button->isVisible ());
    auto const parked_line = topVisibleLine (display);

    display.insertText ("new live decode");
    QApplication::processEvents ();

    QCOMPARE (topVisibleLine (display), parked_line);
    QVERIFY (return_button->isVisible ());
  }

  void formerLivePositionDoesNotResumeFollowing ()
  {
    DisplayText display;
    display.set_configuration (nullptr);
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    auto const former_live_position = scroll_bar->maximum ();

    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    display.insertText ("first newer decode");
    QApplication::processEvents ();
    QVERIFY (scroll_bar->maximum () > former_live_position);

    scroll_bar->setSliderPosition (former_live_position);
    QVERIFY (QMetaObject::invokeMethod (scroll_bar, "sliderMoved",
                                        Q_ARG (int, former_live_position)));
    QApplication::processEvents ();
    QCOMPARE (scroll_bar->value (), former_live_position);
    QVERIFY (return_button->isVisible ());
    auto const parked_line = topVisibleLine (display);

    display.insertText ("second newer decode");
    QApplication::processEvents ();

    QCOMPARE (topVisibleLine (display), parked_line);
    QVERIFY (scroll_bar->value () < scroll_bar->maximum ());
  }

  void returnControlIsAccessibleAndViewportBounded ()
  {
    DisplayText display;
    display.set_configuration (nullptr);
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();

    auto large_font = return_button->font ();
    large_font.setPointSize (30);
    return_button->setFont (large_font);
    display.resize (120, 80);
    QApplication::processEvents ();

    QVERIFY (return_button->isVisible ());
    QCOMPARE (return_button->focusPolicy (), Qt::StrongFocus);
    QVERIFY (return_button->styleSheet ().isEmpty ());
    QVERIFY (display.viewport ()->rect ().contains (return_button->geometry ()));

    QTest::keyClick (return_button, Qt::Key_Space);

    QCOMPARE (scroll_bar->value (), scroll_bar->maximum ());
    QVERIFY (!return_button->isVisible ());
  }

  void unconfiguredDisplayKeepsOriginalFollowBehavior ()
  {
    DisplayText display;
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();
    QVERIFY (scroll_bar->value () < scroll_bar->maximum ());

    display.insertText ("queue update");
    QApplication::processEvents ();

    QCOMPARE (display.textCursor ().block ().text (), QString {"queue update"});
    QVERIFY (display.viewport ()->rect ().intersects (display.cursorRect (display.textCursor ())));
    QVERIFY (!return_button->isVisible ());
  }

  void fontChangePreservesParkedContent ()
  {
    DisplayText display;
    display.set_configuration (nullptr);
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();
    auto const parked_line = topVisibleLine (display);

    auto larger_font = display.contentFont ();
    larger_font.setPointSize (larger_font.pointSize () + 2);
    display.setContentFont (larger_font);
    QApplication::processEvents ();

    QCOMPARE (topVisibleLine (display), parked_line);
    QVERIFY (return_button->isVisible ());
  }

  void decodesFromTopKeepsFollowingAcrossPeriods ()
  {
    createConfiguration (true);
    QVERIFY (configuration_->decodes_from_top ());

    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    display.resize (360, 140);
    display.show ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);

    addPeriod (display, "P0", 30);
    addPeriod (display, "P1", 30);
    addPeriod (display, "P2", 30);
    QCOMPARE (topVisibleDecode (display), QString {"P2 decode 00"});

    auto * scroll_bar = display.verticalScrollBar ();
    auto const live_position = scroll_bar->value ();
    scroll_bar->triggerAction (QAbstractSlider::SliderSingleStepAdd);
    QApplication::processEvents ();

    QVERIFY (scroll_bar->value () > live_position);
    QVERIFY (topVisibleDecode (display).startsWith ("P2"));
    QVERIFY (!return_button->isVisible ());

    addPeriod (display, "P3", 10);

    QCOMPARE (topVisibleDecode (display), QString {"P3 decode 00"});
    QVERIFY (!return_button->isVisible ());
  }

  void rxFrequencyKeepsStickyScrollingWithDecodesFromTopSetting ()
  {
    createConfiguration (true);

    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.resize (360, 140);
    display.show ();
    populateForScrolling (display);

    auto * scroll_bar = display.verticalScrollBar ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);
    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();
    QVERIFY (return_button->isVisible ());
    auto const parked_line = topVisibleLine (display);

    display.insertText ("new live decode");
    QApplication::processEvents ();

    QCOMPARE (topVisibleLine (display), parked_line);
    QVERIFY (return_button->isVisible ());
  }

  void enablingDecodesFromTopResumesFollowing ()
  {
    createConfiguration (false);

    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    display.resize (360, 140);
    display.show ();
    auto * return_button = display.findChild<QToolButton *> ("returnToLiveActivityButton");
    QVERIFY (return_button);

    addPeriod (display, "P0", 30);
    addPeriod (display, "P1", 30);

    auto * scroll_bar = display.verticalScrollBar ();
    scroll_bar->triggerAction (QAbstractSlider::SliderPageStepSub);
    QApplication::processEvents ();
    QVERIFY (return_button->isVisible ());

    QVERIFY (enableDecodesFromTopInSettings ());

    QVERIFY (!return_button->isVisible ());
    addPeriod (display, "P2", 10);
    QCOMPARE (topVisibleDecode (display), QString {"P2 decode 00"});
  }

  void highlightDecodePhrase_data ()
  {
    QTest::addColumn<QString> ("phrase");
    for (auto text : {"CQ TA2ABC KN40", "W9XYZ TA2ABC RR73", "W9XYZ TA2ABC 73",
                      "CQ DX TA2ABC/P KN40", "W9XYZ <TA2ABC> +05", "W9XYZ  TA2ABC -10",
                      "CQ TEST 12345678901234567890123456789"})
      QTest::newRow (text) << QString {text};
  }

  void highlightDecodePhrase ()
  {
    QFETCH (QString, phrase);
    DisplayText display;
    QString const prefix {"124445 -10  0.2 1234 ~ "};
    display.insertText (prefix + phrase + " Turkey");
    display.insertText ("124500 -10  0.2 1234 ~ W9XYZ TA2ABC R-05");
    display.insertText ("CQ  TA2ABC KN40");
    display.insertText ("W9XYZ TA2ABC -10");
    display.insertText ("X" + phrase);
    display.insertText (phrase + "/P");
    display.highlight_callsign (phrase.toLower (), Qt::red, Qt::white, false);
    QTextCursor cursor {display.document ()};
    for (int i = 0; i < display.document ()->characterCount () - 1; ++i)
      {
        cursor.setPosition (i + 1);
        bool const inside = i >= prefix.size () && i < prefix.size () + phrase.size ();
        QCOMPARE (cursor.charFormat ().background ().color () == Qt::red, inside);
        if (inside) QCOMPARE (cursor.charFormat ().foreground ().color (), QColor {Qt::white});
      }
  }

  void highlightDecodePhraseAcrossPeriods ()
  {
    createConfiguration (false, false, true);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    QString const phrase {"CQ TA2ABC KN40"};
    DecodedText const decoded {"060522 -10  0.3  815 ~ CQ TA2ABC KN40"};
    display.insertText ("060507 -10  0.3  815 ~ " + phrase);
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", true, logbook, "20m"));
    QVERIFY (display.toPlainText ().contains ("Turkey"));
    display.highlight_callsign (phrase, Qt::cyan, Qt::black, true);
    QVERIFY (!has_background (display, phrase, Qt::cyan));
    QVERIFY (has_background (display, phrase, Qt::cyan, 1));
    display.highlight_callsign (phrase, Qt::red, Qt::white, false);
    display.refreshThemeColors ();
    QVERIFY (has_background (display, phrase, Qt::red));
    QVERIFY (has_background (display, "KN40", Qt::red, 1));
    QVERIFY (!has_background (display, "Turkey", Qt::red));
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", true, logbook, "20m"));
    QVERIFY (!has_background (display, phrase, Qt::red, 2));
    display.highlight_callsign (phrase, {}, {}, false);
    QVERIFY (!has_background (display, phrase, Qt::red));
    QVERIFY (!has_background (display, "KN40", Qt::red, 1));
  }

  void rejectInvalidDecodePhrases ()
  {
    for (auto target : {" CQ TEST", "CQ TEST ", "   ", "CQ T.*", "CQ [TEST]", "CQ\tTEST",
                        "CQ\nTEST", "CQ TEST 123456789012345678901234567890"})
      {
        DisplayText display;
        display.insertText ("~ " + QString {target} + " END");
        display.highlight_callsign (target, Qt::red, Qt::white, false);
        QTextCursor cursor {display.document ()};
        while (cursor.movePosition (QTextCursor::NextCharacter))
          QVERIFY2 (cursor.charFormat ().background ().color () != Qt::red, target);
      }
  }

  void highlightCallsignMatchesCompleteTokensIgnoringCase ()
  {
    DisplayText display;
    display.insertText ("K1ABC K9ZZZ <K1ABC> K1ABCX K1ABC/P EA8/K1AbC");

    QColor const bg {Qt::red};
    display.highlight_callsign ("k1abc", bg, Qt::white, false);

    QVERIFY (has_background (display, "K1ABC", bg, 0));
    QVERIFY (!has_background (display, "K9ZZZ", bg));
    QVERIFY (has_background (display, "<", bg));
    QVERIFY (has_background (display, "K1ABC", bg, 1));
    QVERIFY (has_background (display, ">", bg));
    QVERIFY (!has_background (display, "K1ABCX", bg));
    QVERIFY (!has_background (display, "K1ABC/P", bg));
    QVERIFY (!has_background (display, "K1AbC", bg));

    display.highlight_callsign ("k1abc/p", bg, Qt::white, false);
    QVERIFY (has_background (display, "K1ABC/P", bg));
  }

  void highlightCallsignRestoresPersistentColorAfterLastPeriodOverride ()
  {
    DisplayText display;
    display.insertText ("124445 -10  0.2 1234 ~ CQ K1ABC FN42");
    display.insertText ("124500 -10  0.2 1234 ~ CQ K1ABC FN42");

    QColor const persistent {Qt::red};
    QColor const last_period {Qt::blue};
    display.highlight_callsign ("K1ABC", persistent, Qt::white, false);
    QVERIFY (has_background (display, "K1ABC", persistent, 1));
    display.highlight_callsign ("K1ABC", last_period, Qt::white, true);
    QVERIFY (has_background (display, "K1ABC", persistent, 0));
    QVERIFY (has_background (display, "K1ABC", last_period, 1));

    display.highlight_callsign ("K1ABC", persistent, Qt::white, false);
    QVERIFY (has_background (display, "K1ABC", persistent, 0));
    QVERIFY (has_background (display, "K1ABC", persistent, 1));
  }

  void highlightCallsignRejectsNonCallsignText ()
  {
    DisplayText display;
    display.insertText ("K1.* K1ABC");

    QColor const bg {Qt::red};
    display.highlight_callsign ("K1.*", bg, Qt::white, false);

    QVERIFY (!has_background (display, "K1.*", bg));
    QVERIFY (!has_background (display, "K1ABC", bg));
  }

  void highlightCallsignCapsActiveEntries ()
  {
    DisplayText display;
    display.insertText ("K0ABC K4999ABC K5000ABC");

    QColor const bg {Qt::red};
    display.highlight_callsign ("CQ K1ABC", bg, Qt::white, false);
    for (int i = 0; i <= 5000; ++i)
      {
        display.highlight_callsign (QString {"K%1ABC"}.arg (i), bg, Qt::white, false);
      }

    QVERIFY (has_background (display, "K0ABC", bg));
    QVERIFY (has_background (display, "K4999ABC", bg));
    QVERIFY (!has_background (display, "K5000ABC", bg));

    QColor const updated {Qt::blue};
    display.highlight_callsign ("K4999ABC", updated, Qt::white, false);
    QVERIFY (has_background (display, "K4999ABC", updated));
    display.highlight_callsign ("K4999ABC", {}, {}, false);
    display.highlight_callsign ("K5000ABC", bg, Qt::white, false);
    QVERIFY (has_background (display, "K5000ABC", bg));
  }

  void customRowAndSenderHighlightingPreservesUnsetChannelsAndOverlays ()
  {
    auto const font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    Theme theme {*qApp};
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (original_sheet);
    });
    theme.apply (Theme::Id::Light, font);

    configuration_.reset ();
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    auto items = DecodeHighlightingModel::default_items ();
    for (auto& item : items)
      if (item.type_ == DecodeHighlightingModel::Highlight::LotW) item.enabled_ = true;
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (items));
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());

    DecodeClassification facts;
    facts.sender = "JA1ABC";
    facts.grid = "PM95";
    AD1CCty::Record entity;
    entity.dxcc = {"Japan", "Japan", "JA"};
    entity.wae = entity.dxcc;
    entity.continent = AD1CCty::Continent::AS;
    facts.entity = entity;
    facts.worked = DecodeClassification::WorkedBefore {false, false, false, true, true, true};
    facts.workedOnBand = facts.worked;
    facts.addHighlights (true); // New DXCC + LoTW User

    auto const resolved_builtin = DecodeHighlightingModel::resolve_colors (
      configuration_->decode_highlighting ().items (), facts.highlights, {}, {});
    QVERIFY (resolved_builtin.background_source_ && *resolved_builtin.background_source_ == DecodeHighlightingModel::Highlight::DXCC);
    QVERIFY (resolved_builtin.foreground_source_ && *resolved_builtin.foreground_source_ == DecodeHighlightingModel::Highlight::LotW);
    auto const dxcc_bg = resolved_builtin.background_;
    auto const lotw_fg = resolved_builtin.foreground_;
    QColor const custom_row_bg {"#224466"};
    QColor const custom_sender_fg {"#00ff88"};

    DecodedText const decode {"073000 -10  0.3 1500 ~  CQ JA1ABC PM95"};

    // 1. Custom row background overrides New DXCC bg while LoTW fg falls through and Orange callsign overlays cleanly.
    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {custom_row_bg, {}}));
    display.highlight_decoded_matches (decode.payload (), {{3, 6, HighlightingRules::Color::Orange}});

    auto const first_block = display.document ()->lastBlock ();
    QCOMPARE (first_block.blockFormat ().background ().color (), custom_row_bg);
    auto format_at = [] (QTextBlock const& block, int offset) {
      QTextCursor cursor {block};
      cursor.setPosition (block.position () + offset + 1);
      return cursor.charFormat ();
    };
    auto const cq_offset = first_block.text ().indexOf ("CQ");
    auto const call_offset = first_block.text ().indexOf ("JA1ABC");
    QCOMPARE (format_at (first_block, cq_offset).foreground ().color (), lotw_fg);
    QCOMPARE (format_at (first_block, call_offset).background ().color (),
              Theme::textColors (Theme::Text::Match).background);

    // 2. Clearing custom row background restores New DXCC bg + LoTW fg; foreground-only custom sender keeps row bg.
    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {}));
    display.highlight_decoded_sender (decode.payload (), 3, 6, {}, custom_sender_fg);
    auto const second_block = display.document ()->lastBlock ();
    QCOMPARE (second_block.blockFormat ().background ().color (), dxcc_bg);
    QCOMPARE (format_at (second_block, cq_offset).foreground ().color (), lotw_fg);
    QCOMPARE (format_at (second_block, call_offset).background ().style (), Qt::NoBrush);
    QCOMPARE (format_at (second_block, call_offset).foreground ().color (), custom_sender_fg);

    // 3. Foreground-only custom sender over Highlight Orange preserves Orange across Light -> Night Red -> Light.
    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {}));
    display.highlight_decoded_matches (decode.payload (), {{3, 6, HighlightingRules::Color::Orange}});
    display.highlight_decoded_sender (decode.payload (), 3, 6, {}, custom_sender_fg);
    auto const third_block = display.document ()->lastBlock ();
    auto const orange_bg = Theme::textColors (Theme::Text::Match).background;
    QCOMPARE (format_at (third_block, call_offset).background ().color (), orange_bg);
    QCOMPARE (format_at (third_block, call_offset).foreground ().color (), custom_sender_fg);

    // 4. Night Red remaps custom colors on theme refresh and Light restores both Orange and custom sender fg.
    theme.apply (Theme::Id::NightRed, font);
    display.refreshThemeColors ();
    QVERIFY (first_block.blockFormat ().background ().color () != custom_row_bg);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QCOMPARE (first_block.blockFormat ().background ().color (), custom_row_bg);
    QCOMPARE (second_block.blockFormat ().background ().color (), dxcc_bg);
    QCOMPARE (format_at (third_block, call_offset).background ().color (), orange_bg);
    QCOMPARE (format_at (third_block, call_offset).foreground ().color (), custom_sender_fg);

    // 5. Colorblind Safe preserves the curated high-contrast New DXCC + LoTW pair (black on mauve) with no custom rules,
    //    and preserves the adapted mauve background when a foreground-only custom row rule overrides text color.
    theme.apply (Theme::Id::ColorblindSafe, font);
    auto const& cb_preset = DecodeHighlightingModel::red_green_color_vision_preset ();
    auto const cb_dxcc = std::find_if (cb_preset.cbegin (), cb_preset.cend (), [] (auto const& c) {
      return c.type_ == DecodeHighlightingModel::Highlight::DXCC;
    });
    QVERIFY (cb_dxcc != cb_preset.cend ());

    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {}));
    auto const cb_builtin_block = display.document ()->lastBlock ();
    QCOMPARE (cb_builtin_block.blockFormat ().background ().color (), cb_dxcc->background_.color ());
    QCOMPARE (format_at (cb_builtin_block, cq_offset).foreground ().color (), cb_dxcc->foreground_.color ());
    QVERIFY (Theme::contrastRatio (cb_builtin_block.blockFormat ().background ().color (),
                                   format_at (cb_builtin_block, cq_offset).foreground ().color ()) >= 4.5);

    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {{}, custom_sender_fg}));
    auto const cb_block = display.document ()->lastBlock ();
    QCOMPARE (cb_block.blockFormat ().background ().color (), cb_dxcc->background_.color ());
    QVERIFY (cb_block.blockFormat ().background ().color () != dxcc_bg);
    QCOMPARE (format_at (cb_block, cq_offset).foreground ().color (), custom_sender_fg);

    auto const cb_lotw = std::find_if (cb_preset.cbegin (), cb_preset.cend (), [] (auto const& c) {
      return c.type_ == DecodeHighlightingModel::Highlight::LotW;
    });
    QVERIFY (cb_lotw != cb_preset.cend ());
    auto const collision = cb_lotw->foreground_.color ();
    QVERIFY (display.displayDecodedText (decode, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, StateColors {collision, {}}));
    auto const adapted = display.document ()->lastBlock ();
    QCOMPARE (adapted.blockFormat ().background ().color (), collision);
    QVERIFY (Theme::contrastRatio (collision, format_at (adapted, cq_offset).foreground ().color ()) >= 4.5);
    theme.apply (Theme::Id::Light, font);
    display.refreshThemeColors ();
    QCOMPARE (format_at (adapted, cq_offset).foreground ().color (), lotw_fg);
    theme.apply (Theme::Id::ColorblindSafe, font);
    display.refreshThemeColors ();
    QVERIFY (Theme::contrastRatio (collision, format_at (adapted, cq_offset).foreground ().color ()) >= 4.5);
  }

  void formatDecodedRowMatchesLiveBandActivityFormatting ()
  {
    configuration_.reset ();
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    settings_->setValue ("Configuration/GridMap", true);
    settings_->setValue ("Configuration/Align", true);
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    auto const grid_path = configuration_->writeable_data_dir ().filePath ("grid.dat");
    bool const had_grid_file = QFile::exists (grid_path);
    QByteArray original_grid;
    if (had_grid_file)
      {
        QFile existing {grid_path};
        QVERIFY (existing.open (QIODevice::ReadOnly));
        original_grid = existing.readAll ();
      }
    auto const restore_grid = qScopeGuard ([&] {
      if (had_grid_file)
        {
          QFile restore {grid_path};
          if (restore.open (QIODevice::WriteOnly | QIODevice::Truncate)) restore.write (original_grid);
        }
      else
        {
          QFile::remove (grid_path);
        }
    });
    {
      QFile grid_file {grid_path};
      QVERIFY (grid_file.open (QIODevice::WriteOnly | QIODevice::Truncate));
      grid_file.write ("DM<\n\t78:CO>\n");
    }
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());

    DecodedText const kl7_in_co {"073000 -08  0.2 1400 ~  CQ KL7YY DM78"};
    DecodeClassification facts;
    facts.sender = "KL7YY";
    facts.grid = "DM78";
    AD1CCty::Record entity;
    entity.dxcc = {"Alaska", "Alaska", "KL"};
    entity.wae = entity.dxcc;
    entity.continent = AD1CCty::Continent::NA;
    facts.entity = entity;
    facts.worked = DecodeClassification::WorkedBefore {false, false, false, true, true, true};
    facts.workedOnBand = facts.worked;
    facts.addHighlights (false);

    DisplayText::FormatDecodeRowOptions options;
    options.my_call = "W9XYZ";
    options.mode = "FT8";
    options.display_dxcc_entity = true;
    options.distance = "1234 km";
    auto const formatted = DisplayText::formatDecodedRow (configuration_.get (), kl7_in_co, facts, logbook, options);

    QVERIFY (display.displayDecodedText (kl7_in_co, "W9XYZ", "FT8", true, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, "1234 km", true,
                                         &facts, true));
    auto const live_line = display.document ()->lastBlock ().text ();
    QCOMPARE (formatted.text, live_line);
    QVERIFY (formatted.text.contains ("U.S.A."));
    QVERIFY (!formatted.text.contains ("Alaska"));
    QVERIFY (formatted.text.contains ("CO"));
    QVERIFY (formatted.text.contains ("[1234 km]"));
  }

  void hiddenStationMutesMyCallAlerts ()
  {
    configuration_.reset ();
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    settings_->setValue ("Configuration/alert_Enabled", true);
    settings_->setValue ("Configuration/alert_MyCall", true);
    settings_->setValue ("Configuration/alert_CQ", true);
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());

    DecodedText const caller {"073000 -10  0.3 1500 ~  K1ABC K8WNT -10"};
    DecodeClassification facts;
    facts.sender = "K8WNT";
    facts.addHighlights (false);
    DisplayText::FormatDecodeRowOptions opts;
    opts.my_call = "K1ABC";
    opts.mode = "FT8";
    auto const formatted = DisplayText::formatDecodedRow (configuration_.get (), caller, facts, logbook, opts);

    auto const my_name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::MyCall);
    // Ordinary runtime mute (e.g. worked-today skip) keeps My Call audible.
    auto const ordinary_preview = DisplayText::previewDecodeAlerts (
      configuration_->builtin_decode_rules (), caller, facts, {&formatted}, false, true, false);
    QVERIFY (ordinary_preview.queued.contains (my_name));
    play_MyCall = false;
    QVERIFY (display.displayDecodedText (caller, "K1ABC", "FT8", false, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, {}, true, {}, false));
    QVERIFY (play_MyCall);

    // Hidden station mutes all alerts including My Call.
    auto const hidden_preview = DisplayText::previewDecodeAlerts (
      configuration_->builtin_decode_rules (), caller, facts, {&formatted}, false, true, true);
    QVERIFY (!hidden_preview.queued.contains (my_name));
    play_MyCall = false;
    QVERIFY (display.displayDecodedText (caller, "K1ABC", "FT8", false, logbook, "20m",
                                         false, false, false, 0.0f, false, -99, {}, true,
                                         &facts, true, {}, true, {}, true));
    QVERIFY (!play_MyCall);
  }

  void contextMenuHideAndUndoStrip ()
  {
    createConfiguration (false);
    LogBook logbook {&configuration_->history_settings ()};
    DisplayText display;
    display.set_configuration (configuration_.get (), true);
    display.resize (480, 200);
    display.setFrameStyle (QFrame::Box | QFrame::Plain);
    display.setLineWidth (10);
    display.show ();

    DecodedText const previous {"072945 -11  0.4 1400 ~  CQ K9XYZ EN51"};
    QVERIFY (display.displayDecodedText (previous, "K1ABC", "FT8", false, logbook, "20m"));
    DecodedText const compound {"073000 -10  0.3 1500 ~  CQ W1AW/4KY FN31"};
    QVERIFY (display.displayDecodedText (compound, "K1ABC", "FT8", false, logbook, "20m"));
    auto cursor = display.document ()->find ("W1AW/4KY");
    QVERIFY (!cursor.isNull ());
    cursor.clearSelection ();
    auto const rect = display.cursorRect (cursor);
    QPoint const pos {rect.x (), rect.top () + 1};

    bool hidden_state {false};
    display.setHiddenStationQuery ([&hidden_state] (QString const&) { return hidden_state; });

    QSignalSpy hide_spy (&display, &DisplayText::hideStationRequested);
    QSignalSpy unhide_spy (&display, &DisplayText::unhideStationRequested);
    QSignalSpy manage_spy (&display, &DisplayText::manageFiltersRequested);

    auto const labels = ContextMenuTest::open (display, pos, "Hide W1AW/4KY");
    QVERIFY (labels.contains ("Copy Callsign"));
    QVERIFY (labels.contains ("Copy Grid"));
    ContextMenuTest::open (display, pos, "Hide all W1AW (incl. portable)");
    ContextMenuTest::open (display, pos, "Manage Filters…");
    QCOMPARE (hide_spy.count (), 2);
    QCOMPARE (hide_spy.at (0).at (0).toString (), QStringLiteral ("W1AW/4KY"));
    QCOMPARE (hide_spy.at (0).at (1).toBool (), false);
    QCOMPARE (hide_spy.at (1).at (0).toString (), QStringLiteral ("W1AW"));
    QCOMPARE (hide_spy.at (1).at (1).toBool (), true);
    QCOMPARE (manage_spy.count (), 1);

    hidden_state = true;
    bool portable_hidden_state {false};
    display.setHiddenPortableQuery ([&portable_hidden_state] (QString const&) { return portable_hidden_state; });
    auto const hidden_labels = ContextMenuTest::open (display, pos, "Unhide W1AW/4KY");
    QVERIFY (hidden_labels.contains ("Hide all W1AW (incl. portable)"));
    QCOMPARE (unhide_spy.count (), 1);
    QCOMPARE (unhide_spy.at (0).at (0).toString (), QStringLiteral ("W1AW/4KY"));
    portable_hidden_state = true;
    auto const portable_labels = ContextMenuTest::open (display, pos, "Unhide W1AW/4KY");
    QVERIFY (!portable_labels.contains ("Hide all W1AW (incl. portable)"));

    // Transient Undo strip shows without stealing focus, runs callbacks, and lets Escape reach the parent.
    struct EscapeCatcher final : QWidget
    {
      int escape_count {0};
      void keyPressEvent (QKeyEvent * event) override
      {
        if (event->key () == Qt::Key_Escape) { ++escape_count; event->accept (); return; }
        QWidget::keyPressEvent (event);
      }
    };
    EscapeCatcher host;
    auto * host_layout = new QVBoxLayout {&host};
    host_layout->addWidget (&display);
    host.resize (520, 260);
    host.show ();

    bool secondary_ran {false};
    bool undo_ran {false};
    display.setFocus ();
    display.showHideConfirmation ("W1AW/4KY hidden", "Hide all W1AW portable",
                                  [&] { secondary_ran = true; }, [&] { undo_ran = true; });
    auto * strip = display.findChild<QWidget *> ("hideConfirmationStrip");
    auto * undo_btn = display.findChild<QToolButton *> ("hideConfirmationUndoButton");
    auto * secondary_btn = display.findChild<QToolButton *> ("hideConfirmationSecondaryButton");
    QVERIFY (strip && strip->isVisible ());
    QVERIFY (undo_btn && undo_btn->isVisible () && secondary_btn && secondary_btn->isVisible ());
    QVERIFY (!strip->isAncestorOf (QApplication::focusWidget ()));
    secondary_btn->click ();
    QVERIFY (secondary_ran);
    QVERIFY (!strip->isVisible ());

    display.showHideConfirmation ("W1AW hidden", {}, {}, [&] { undo_ran = true; });
    QVERIFY (strip->isVisible ());
    undo_btn->setFocus (Qt::TabFocusReason);
    QTest::keyClick (undo_btn, Qt::Key_Escape);
    QVERIFY (!strip->isVisible ());
    QCOMPARE (host.escape_count, 1);

    display.showHideConfirmation ("W1AW hidden", {}, {}, [&] { undo_ran = true; });
    QVERIFY (strip->isVisible ());
    undo_btn->click ();
    QVERIFY (undo_ran);
    QVERIFY (!strip->isVisible ());

    // Ephemeral displayed callsign highlighting must not pollute persistent highlighted_calls_.
    display.setHighlightedHoundText ("K1ABC        FN31  -10\nW1AW         FN31  -12\n");
    display.highlight_displayed_callsign ("K1ABC", Theme::Text::Blocked);
    display.clear ();
    display.insertText ("K1ABC FN31", QColor {}, QColor {}, "K1ABC");
    auto check_cursor = display.document ()->find ("K1ABC");
    QVERIFY (!check_cursor.isNull ());
    QCOMPARE (check_cursor.charFormat ().background ().style (), Qt::NoBrush);
    display.setParent (nullptr);
  }
};

QTEST_MAIN (TestDisplayText)

#include "test_displaytext.moc"
