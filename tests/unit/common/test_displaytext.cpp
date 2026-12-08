#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QMouseEvent>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QPainter>
#include <QScopeGuard>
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

#include <memory>

#include "commons.h"
#include "Configuration.hpp"
#include "DecodeContextBuilder.hpp"
#include "DecodeOperatingContext.hpp"
#include "MetaDataRegistry.hpp"
#include "JttyReceiveLine.hpp"
#include "Decoder/decodedtext.h"
#include "logbook/logbook.h"
#include "models/DecodeHighlightingModel.hpp"
#include "widgets/JttyMessages.hpp"
#include "widgets/DecodeHighlightingListView.hpp"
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

  void createConfiguration (bool decodes_from_top, bool include_wae = false, bool show_countries = false)
  {
    configuration_.reset ();
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    settings_->setValue ("Configuration/DecodesFromTop", decodes_from_top);
    settings_->setValue ("Configuration/IncludeWAEEntities", include_wae);
    settings_->setValue ("Configuration/AlwaysShowCountryNames", show_countries);
    if (show_countries)
      {
        auto highlights = DecodeHighlightingModel::default_items ();
        for (auto& highlight : highlights)
          highlight.enabled_ = highlight.type_ == DecodeHighlightingModel::Highlight::CQ;
        settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
      }
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (), nullptr});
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
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
    for (int i = 0; i < 4; ++i)
      QCOMPARE (formatAt (bracketBlock, bracketCallStart + i).background (),
                QBrush {Theme::textColors (Theme::Text::Match).background});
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
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
    QTest::addColumn<bool> ("clear");
    QTest::newRow ("clear") << true;
    QTest::newRow ("eviction") << false;
  }

  void decodeSpanHighlightDoesNotRetargetAfterClearOrEviction ()
  {
    QFETCH (bool, clear);
    createConfiguration (false);
    LogBook logbook {configuration_.get ()};
    DisplayText display;
    display.set_configuration (configuration_.get ());
    display.document ()->setMaximumBlockCount (2);
    QString const message {"CQ K1ABC FN42"};
    DecodedText decoded {QString {"060522 -10  0.3  815 ~  %1"}.arg (message)};
    QCOMPARE (decoded.message ().trimmed (), message);
    QVERIFY (display.displayDecodedText (decoded, "W1AAA", "FT8", false, logbook, "20m"));
    if (clear) display.clear ();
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
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (), nullptr});
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (), nullptr});
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
    LogBook logbook {configuration_.get ()};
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
};

QTEST_MAIN (TestDisplayText)

#include "test_displaytext.moc"
