#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFocusEvent>
#include <QFileDialog>
#include <QTableWidget>
#include <QFontDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QSettings>
#include <QSerialPortInfo>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QTranslator>
#include <algorithm>
#include <memory>

#include "Configuration.hpp"
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QMediaDevices>
#endif
#include "DecodeRuleSettings.hpp"
#include "MetaDataRegistry.hpp"
#include "MultiSettings.hpp"
#include "qt_helpers.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "models/IARURegions.hpp"
#include "widgets/AlertSound.hpp"
#include "widgets/AlertSoundsDialog.hpp"
#include "widgets/DecodeRulesDialog.hpp"
#include "widgets/LazyFillComboBox.hpp"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0; }

class TestConfigurationPreferences final : public QObject
{
  Q_OBJECT

  class PreferencesNetwork : public QNetworkAccessManager
  {
  public:
    QByteArray cloudlogAuthReply;
    int cloudlogRequests {};

  protected:
    QNetworkReply * createRequest (Operation op, QNetworkRequest const& request, QIODevice * data) override
    {
      if (request.url ().host () == QStringLiteral ("cloudlog.test"))
        {
          ++cloudlogRequests;
          QNetworkRequest reply {QUrl::fromEncoded ("data:application/json;base64," + cloudlogAuthReply.toBase64 ())};
          return QNetworkAccessManager::createRequest (GetOperation, reply, nullptr);
        }
      return QNetworkAccessManager::createRequest (op, request, data);
    }
  };

  QTemporaryDir directory_;
  PreferencesNetwork network_;
  std::unique_ptr<QSettings> settings_;
  std::unique_ptr<Configuration> configuration_;
  QDialog * dialog_ {};
  QComboBox * language_ {};

  void loadConfiguration (QSettings * settings = nullptr)
  {
    auto serial_ports = [] {
      static auto const snapshot = QSerialPortInfo::availablePorts ();
      return snapshot;
    };
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings ? settings : settings_.get (),
                                             nullptr, nullptr, serial_ports});
    dialog_ = nullptr;
    for (auto widget : QApplication::topLevelWidgets ())
      if (widget->objectName () == "configuration_dialog") dialog_ = qobject_cast<QDialog *> (widget);
    QVERIFY (dialog_);
    language_ = dialog_->findChild<QComboBox *> ("language_combo_box");
    QVERIFY (language_);
    ensureAudioChoices ();
  }

  void ensureAudioChoices ()
  {
    for (auto name : {"sound_input_combo_box", "sound_input_channel_combo_box",
                      "sound_output_combo_box", "sound_output_channel_combo_box"})
      {
        auto combo = dialog_->findChild<QComboBox *> (name);
        QVERIFY (combo);
        if (combo->currentIndex () < 0) combo->addItem ("Test audio");
      }
  }

  // Return the displayed size, accepting a new size or cancelling the chooser.
  int visitFontChooser (char const * buttonName, int newSize = 0)
  {
    auto button = dialog_->findChild<QPushButton *> (buttonName);
    if (!button) return -1;
    int initialSize = -1;
    QObject lifetime;
    QTimer::singleShot (0, &lifetime, [&] {
        auto modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        if (auto chooser = qobject_cast<QFontDialog *> (modal))
          {
            auto font = chooser->currentFont ();
            initialSize = font.pointSize ();
            if (newSize > 0)
              {
                font.setPointSize (newSize);
                chooser->setCurrentFont (font);
                chooser->accept ();
                return;
              }
          }
        if (modal) modal->reject ();
      });
    button->click ();
    return initialSize;
  }

  template<typename Visit>
  void visitDecodeRuleEditor (Visit visit)
  {
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    auto * page = dialog_->findChild<QWidget *> ("decode_rules_tab");
    auto * editor = dialog_->findChild<DecodeRulesEditorWidget *> ("decode_rules_editor");
    QVERIFY (tabs && page && editor);
    tabs->setCurrentWidget (page);
    visit (*editor);
  }

  static void cancelAlertTest (QString const& reason, std::function<void ()> const& run)
  {
    QObject lifetime;
    bool confirmed = false;
    QTimer::singleShot (0, &lifetime, [&] {
      auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([modal] {if (modal && modal->isVisible ()) modal->reject ();});
      auto * prompt = qobject_cast<QMessageBox *> (modal);
      QVERIFY (prompt);
      QVERIFY (prompt->text ().contains ("Radio TX"));
      QVERIFY (prompt->informativeText ().contains (reason));
      QVERIFY (prompt->informativeText ().contains ("VOX"));
      auto * cancel = prompt->button (QMessageBox::Cancel);
      QVERIFY (cancel);
      QVERIFY (prompt->defaultButton () == cancel);
      confirmed = true;
      cancel->click ();
    });
    run ();
    QVERIFY (confirmed);
  }

  static AudioDeviceInfo txDevice (QComboBox * combo, int index)
  {
    using AudioInfo = QPair<AudioDeviceInfo, QList<QVariant>>;
    return combo->itemData (index).value<AudioInfo> ().first;
  }

  static void answerDeletePrompt (QPushButton * remove, QString const& title, QMessageBox::ButtonRole choice)
  {
    QObject lifetime;
    bool answered = false;
    QTimer::singleShot (0, &lifetime, [&] {
      auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([modal] {if (modal && modal->isVisible ()) modal->reject ();});
      auto * confirm = qobject_cast<QMessageBox *> (modal);
      QVERIFY (confirm);
      QCOMPARE (confirm->textFormat (), Qt::PlainText);
      QVERIFY (confirm->text ().contains (title));
      auto * cancel = confirm->button (QMessageBox::Cancel);
      QVERIFY (cancel);
      QVERIFY (confirm->defaultButton () == cancel);
      for (auto * button : confirm->buttons ())
        if (confirm->buttonRole (button) == choice)
          {
            answered = true;
            button->click ();
            return;
          }
    });
    remove->click ();
    QVERIFY (answered);
  }

private Q_SLOTS:
  void initTestCase ()
  {
    QApplication::setAttribute (Qt::AA_DontUseNativeDialogs);
    register_types ();
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setApplicationName ("test_configuration_preferences");
    QVERIFY (directory_.isValid ());
  }

  void init ()
  {
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
  }

  void cleanup ()
  {
    configuration_.reset ();
    settings_.reset ();
  }

  void workingFrequenciesMeasureContentsWhenShown ()
  {
    loadConfiguration ();
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    auto * general = dialog_->findChild<QWidget *> ("general_tab");
    auto * page = dialog_->findChild<QWidget *> ("frequencies_tab");
    auto * table = dialog_->findChild<QTableView *> ("frequencies_table_view");
    QVERIFY (tabs && general && page && table);
    QVERIFY (table->model ()->rowCount () > 0);

    class MeasuredItem final : public QStyledItemDelegate
    {
    public:
      using QStyledItemDelegate::QStyledItemDelegate;
      QSize sizeHint (QStyleOptionViewItem const&, QModelIndex const&) const override
      {
        ++measurements;
        return size;
      }
      QSize size {150, 40};
      mutable int measurements {};
    };
    auto * item = new MeasuredItem {table};
    int const column = table->horizontalHeader ()->logicalIndex (0);
    QVERIFY (!table->isColumnHidden (column));
    table->setItemDelegateForColumn (column, item);

    tabs->setCurrentWidget (page);
    dialog_->show ();
    QTRY_VERIFY (table->columnWidth (column) >= item->size.width ());
    QTRY_VERIFY (table->rowHeight (0) >= item->size.height ());
    QVERIFY (item->measurements > 0);

    tabs->setCurrentWidget (general);
    QVERIFY (!table->isVisible ());
    item->size = {215, 63};
    item->measurements = 0;
    table->setStyleSheet ("QTableView { font-size: 17pt; }");
    table->horizontalHeader ()->length ();
    table->verticalHeader ()->length ();
    QCOMPARE (item->measurements, 0);

    tabs->setCurrentWidget (page);
    QTRY_VERIFY (table->columnWidth (column) >= item->size.width ());
    QTRY_VERIFY (table->rowHeight (0) >= item->size.height ());
    QVERIFY (item->measurements > 0);
  }

  void colorPresetMenuReflectsPendingHighlightColors ()
  {
    loadConfiguration ();
    auto checked_presets = [] (QMenu * menu) {
        menu->popup (QPoint {});
        QStringList checked;
        for (auto action : menu->actions ())
          if (action->isChecked ()) checked.append (action->text ());
        menu->hide ();
        return checked;
      };

    QString const default_preset {"Default 1 colors (original)"};
    QString const red_green {"Red/green color-vision friendly"};
    auto visit = [&] (bool edit) {
      visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
        auto * menu = editor.findChild<QMenu *> ("decode_rule_color_presets");
        QVERIFY (menu);
        QCOMPARE (checked_presets (menu), QStringList {default_preset});
        if (!edit) return;

        auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
        QVERIFY (list);
        auto const name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::MyCall);
        auto const rows = list->findItems (name, Qt::MatchStartsWith);
        QCOMPARE (rows.size (), 1);
        list->setCurrentItem (rows.first ());
        QAction * red_green_action = nullptr;
        for (auto * action : menu->actions ())
          if (action->text () == red_green) red_green_action = action;
        QVERIFY (red_green_action);
        red_green_action->trigger ();
        QCOMPARE (checked_presets (menu), QStringList {red_green});

        auto * highlight = editor.findChild<QCheckBox *> ("decode_rule_builtin_highlight");
        QVERIFY (highlight && highlight->isChecked ());
        highlight->click ();
        QCOMPARE (checked_presets (menu), QStringList {red_green});
        highlight = editor.findChild<QCheckBox *> ("decode_rule_builtin_highlight");
        QVERIFY (highlight && !highlight->isChecked ());
        highlight->click ();
        auto * background = editor.findChild<QPushButton *> ("decode_rule_builtin_background");
        QVERIFY (background && background->isEnabled ());
        QTimer::singleShot (0, &editor, [] {
          auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
          auto * chooser = qobject_cast<QColorDialog *> (modal);
          if (chooser)
            {
              chooser->setCurrentColor (Qt::magenta);
              chooser->accept ();
            }
          else if (modal) modal->reject ();
          QVERIFY (chooser);
        });
        background->click ();
        QVERIFY (checked_presets (menu).isEmpty ());
      });
    };
    visit (true);
    QVERIFY (configuration_->decode_highlighting ().items () == DecodeHighlightingModel::default_items ());
    dialog_->reject ();
    visit (false);
  }

  void cancellingDecodedFontChooserKeepsPendingChoice ()
  {
    loadConfiguration ();
    auto const original = configuration_->decoded_text_font ();
    auto const textFont = configuration_->text_font ();
    int const size = original.pointSize () + 4;
    QSignalSpy changes {configuration_.get (), &Configuration::decoded_text_font_changed};
    QVERIFY (visitFontChooser ("decoded_text_font_push_button", size) > 0);
    QCOMPARE (visitFontChooser ("decoded_text_font_push_button"), size);
    QCOMPARE (configuration_->decoded_text_font (), original);
    QCOMPARE (changes.count (), 0);
    dialog_->accept ();
    QCOMPARE (configuration_->decoded_text_font ().pointSize (), size);
    QCOMPARE (changes.count (), 1);
    QCOMPARE (configuration_->text_font (), textFont);
    QCOMPARE (font_setting (*settings_, "Configuration/DecodedTextFont"),
              configuration_->decoded_text_font ().toString ());
  }

  void cancellingSettingsDiscardsBothFontChoices ()
  {
    loadConfiguration ();
    dialog_->accept ();
    auto const textFont = configuration_->text_font ();
    auto const decodedFont = configuration_->decoded_text_font ();
    QSignalSpy textChanges {configuration_.get (), &Configuration::text_font_changed};
    QSignalSpy decodedChanges {configuration_.get (), &Configuration::decoded_text_font_changed};
    QVERIFY (visitFontChooser ("font_push_button", textFont.pointSize () + 4) > 0);
    QVERIFY (visitFontChooser ("decoded_text_font_push_button", decodedFont.pointSize () + 4) > 0);
    dialog_->reject ();

    QTimer::singleShot (0, dialog_, [this] {
        ensureAudioChoices ();
        dialog_->accept ();
      });
    QCOMPARE (configuration_->exec (), int (QDialog::Accepted));
    QCOMPARE (configuration_->text_font (), textFont);
    QCOMPARE (configuration_->decoded_text_font (), decodedFont);
    QCOMPARE (textChanges.count (), 0);
    QCOMPARE (decodedChanges.count (), 0);
    QCOMPARE (font_setting (*settings_, "Configuration/Font"), textFont.toString ());
    QCOMPARE (font_setting (*settings_, "Configuration/DecodedTextFont"), decodedFont.toString ());
  }

  void preferenceInitialization ()
  {
    loadConfiguration ();
    QCOMPARE (language_->currentData ().toString (), QString {});
    configuration_->set_ui_language_preference ("en");
    QCOMPARE (language_->currentData ().toString (), QString {"en"});
    configuration_->set_ui_language_preference ("unavailable");
    QCOMPARE (language_->currentData ().toString (), QString {});
  }

  void directRuleEditingKeepsNestedSettingsFromApplyingASecondDraft ()
  {
    settings_->setValue ("Configuration/Territory2", "Scotland");
    loadConfiguration ();
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    auto * page = dialog_->findChild<QWidget *> ("decode_rules_tab");
    QVERIFY (tabs && page);
    auto const index = tabs->indexOf (page);
    QVERIFY (tabs->isTabEnabled (index));
    QObject lifetime;
    QTimer::singleShot (0, &lifetime, [&] {
      auto * direct = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      QVERIFY (direct);
      auto close = qScopeGuard ([direct] {if (direct->isVisible ()) direct->reject ();});
      auto * list = direct->findChild<QListWidget *> ("decode_rule_list");
      QVERIFY (list);
      auto const rows = list->findItems ("Territory 2 (Scotland)", Qt::MatchStartsWith);
      QCOMPARE (rows.size (), 1);
      rows.first ()->setCheckState (Qt::Checked);
      QTimer::singleShot (0, &lifetime, [&] {
        auto reject = qScopeGuard ([&] {if (dialog_->isVisible ()) dialog_->reject ();});
        QVERIFY (dialog_->isVisible ());
        QVERIFY (!tabs->isTabEnabled (index));
        ensureAudioChoices ();
        dialog_->accept ();
      });
      QCOMPARE (configuration_->exec (), int (QDialog::Accepted));
      QVERIFY (!configuration_->builtin_decode_rules ().enabled ("HideTerritory2"));
      direct->accept ();
    });
    QVERIFY (configuration_->edit_decode_rules (nullptr));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("HideTerritory2"));
    QVERIFY (tabs->isTabEnabled (index));
  }

  void legacyWhitelistSwitchKeepsFallbackWantedAlertInSync ()
  {
    for (int version : {0, 99})
      {
        QVariantMap const document {{"version", version}};
        settings_->setValue ("Configuration/UnifiedDecodeRules", document);
        settings_->setValue ("Configuration/alert_Wanted", true);
        loadConfiguration ();
        QVERIFY (!configuration_->unified_decode_rules_available ());
        for (bool enabled : {true, false})
          {
            QVERIFY (configuration_->set_decode_rule_menu_switch ("HighlightWhitelistEntries", enabled));
            QCOMPARE (configuration_->builtin_decode_rules ().enabled ("WantedWhitelist"), enabled);
            QCOMPARE (settings_->value ("Common/HighlightWhitelistEntries").toBool (), enabled);
            QCOMPARE (settings_->value ("Configuration/UnifiedDecodeRules").toMap (), document);
          }
      }
  }

  void legacyWhitelistSwitchCanRetryAfterWriteFailure ()
  {
    QFile blocker {directory_.filePath ("blocked")};
    QVERIFY (blocker.open (QIODevice::WriteOnly));
    blocker.close ();
    settings_.reset (new QSettings {directory_.filePath ("blocked/profile.ini"), QSettings::IniFormat});
    QVariantMap const document {{"version", 99}};
    settings_->setValue ("Configuration/UnifiedDecodeRules", document);
    settings_->setValue ("Configuration/alert_Wanted", true);
    loadConfiguration ();
    QVERIFY (!configuration_->unified_decode_rules_available ());
    QVERIFY (!configuration_->set_decode_rule_menu_switch ("HighlightWhitelistEntries", true));
    QVERIFY (!configuration_->builtin_decode_rules ().enabled ("WantedWhitelist"));
    QVERIFY (!settings_->contains ("Common/HighlightWhitelistEntries"));
    settings_->sync ();
    QCOMPARE (settings_->status (), QSettings::AccessError);

    QVERIFY (blocker.remove ());
    QVERIFY (QDir {directory_.path ()}.mkdir ("blocked"));
    QVERIFY (configuration_->set_decode_rule_menu_switch ("HighlightWhitelistEntries", true));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("WantedWhitelist"));
    auto const copy = directory_.filePath ("verified.ini");
    QVERIFY (QFile::copy (settings_->fileName (), copy));
    QSettings reopened {copy, QSettings::IniFormat};
    QVERIFY (reopened.value ("Common/HighlightWhitelistEntries").toBool ());
    QCOMPARE (reopened.value ("Configuration/UnifiedDecodeRules").toMap (), document);
  }

  void decodeRulesRetainHistoryOnlyDuringPreviewSessions ()
  {
    loadConfiguration ();
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    auto * general = dialog_->findChild<QWidget *> ("general_tab");
    auto * rules = dialog_->findChild<QWidget *> ("decode_rules_tab");
    QVERIFY (tabs && general && rules);
    std::weak_ptr<int> retained;
    int acquisitions = 0;
    configuration_->set_decode_rule_samples ([&] {
      DecodeRules::EditorSample sample;
      auto snapshot = std::make_shared<int> (++acquisitions);
      retained = snapshot;
      sample.label = QString::number (*snapshot);
      sample.context.history_ = [snapshot] (DecodeRules::CallCandidate const&, DecodeRules::HistoryQuery const&) {
        DecodeRules::HistoryFact fact;
        fact.provenance_.revision_ = *snapshot;
        return fact;
      };
      return QList<DecodeRules::EditorSample> {sample};
    });
    tabs->setCurrentWidget (general);
    dialog_->show ();
    dialog_->reject ();
    QCOMPARE (acquisitions, 0);
    for (int session = 1; session <= 3; ++session)
      {
        dialog_->show ();
        tabs->setCurrentWidget (rules);
        QVERIFY (!retained.expired ());
        tabs->setCurrentWidget (general);
        tabs->setCurrentWidget (rules);
        QCOMPARE (acquisitions, session);
        if (session == 1) dialog_->reject ();
        else if (session == 2) dialog_->close ();
        else dialog_->accept ();
        QVERIFY (!dialog_->isVisible ());
        QVERIFY (retained.expired ());
      }
    QCOMPARE (acquisitions, 3);
    configuration_->set_decode_rule_samples ({});
  }

  void normalizingDetachedConditionLeavesNewRuleUntouched ()
  {
    DecodeRulesEditorWidget editor {{}, {}};
    auto * add = editor.findChild<QPushButton *> ("decode_rule_new");
    QVERIFY (add);
    add->click ();
    auto * field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
    QVERIFY (field);
    field->setCurrentText ("Sender callsign (Exact)");
    QPointer<QPlainTextEdit> calls = editor.findChild<QPlainTextEdit *> ("decode_rule_value_1");
    QVERIFY (calls);
    calls->setPlainText ("k1abc, w2xyz");

    // Deliver focus loss after the selection changes, independent of platform button focus policy.
    add->click ();
    if (calls)
      {
        QFocusEvent focus_out {QEvent::FocusOut};
        QApplication::sendEvent (calls, &focus_out);
        QCOMPARE (calls->toPlainText (), QStringLiteral ("K1ABC\nW2XYZ"));
      }
    auto const rules = editor.effective_rules ();
    QCOMPARE (rules.size (), 2);
    QCOMPARE (rules.first ().definition_.expression_.children_.first ().condition_.values_,
              (QStringList {"K1ABC", "W2XYZ"}));
    QVERIFY (rules.last ().definition_.expression_.children_.first ().condition_.values_.isEmpty ());
  }

  void detachedSpinBoxCannotChangeReplacementCondition ()
  {
    DecodeRulesEditorWidget editor {{}, {}};
    auto * add = editor.findChild<QPushButton *> ("decode_rule_new");
    QVERIFY (add);
    add->click ();
    auto * field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
    QVERIFY (field);
    field->setCurrentText ("SNR is at least");
    QPointer<QDoubleSpinBox> bound = editor.findChild<QDoubleSpinBox *> ("decode_rule_value_1");
    QVERIFY (bound);
    bound->setValue (-15.);
    add->click ();
    auto const before = editor.effective_rules ();
    QCOMPARE (before.size (), 2);
    QCOMPARE (before.first ().definition_.expression_.children_.first ().condition_.minimum_, -15.);

    // Force a late value commit while the retired row awaits deferred deletion.
    if (bound) bound->setValue (-8.);
    QCOMPARE (editor.effective_rules ().last ().definition_.expression_.children_.first ().condition_.minimum_,
              before.last ().definition_.expression_.children_.first ().condition_.minimum_);
  }

  void actionViewsStayReadableAtCompactWidths ()
  {
    DecodeRulesEditorWidget editor {{}, {}};
    auto * bar = editor.findChild<QWidget *> ("decode_rule_view");
    auto * search = editor.findChild<QLineEdit *> ("decode_rule_search");
    auto * alerts = editor.findChild<QAbstractButton *> ("decode_rule_view_alerts");
    QVERIFY (bar && search && alerts);
    auto const buttons = bar->findChildren<QAbstractButton *> ();
    QCOMPARE (buttons.size (), 4);
    auto font = editor.font ();
    font.setPointSize (18);
    editor.setFont (font);
    editor.resize (820, 680);
    editor.show ();
    QTRY_VERIFY (alerts->isVisible ());
    alerts->click ();
    search->setText ("CQ");
    editor.resize (560, 680);
    for (auto * button : buttons)
      QTRY_VERIFY (button->width () >= button->sizeHint ().width ());

    // Longer translations must wrap without changing the active view.
    auto * first = editor.findChild<QAbstractButton *> ("decode_rule_view_all");
    auto * last = editor.findChild<QAbstractButton *> ("decode_rule_view_filters");
    QVERIFY (first && last);
    for (auto * button : buttons) button->setMinimumWidth (editor.width () / 3);
    // The view may already span two rows before Qt applies the new minimum widths.
    bar->layout ()->activate ();
    QTRY_VERIFY (last->geometry ().top () > first->geometry ().bottom ());
    for (auto * button : buttons)
      {
        QTRY_VERIFY (button->width () >= button->sizeHint ().width ());
        QTRY_VERIFY (bar->rect ().contains (button->geometry ()));
        for (auto * other : buttons)
          if (button != other) QVERIFY (!button->geometry ().intersects (other->geometry ()));
      }
    QVERIFY (alerts->isChecked ());
    QCOMPARE (search->text (), QStringLiteral ("CQ"));
  }

  void compactRulesEditorKeepsListsReadableAndRemembersPreviewChoice ()
  {
    loadConfiguration ();
    auto font = dialog_->font ();
    font.setPointSize (18);
    dialog_->setFont (font);
    dialog_->show ();
    visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
      auto * toggle = editor.findChild<QToolButton *> ("decode_rule_preview_toggle");
      auto * preview = editor.findChild<QTextBrowser *> ("decode_rule_preview");
      auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
      auto * details = editor.findChild<QScrollArea *> ();
      QVERIFY (toggle && preview && list && details);
      dialog_->resize (800, 600);
      auto * split = editor.findChild<QSplitter *> (QString {}, Qt::FindDirectChildrenOnly);
      QVERIFY (split && split->orientation () == Qt::Vertical);
      QTRY_VERIFY (toggle->isVisible () && !toggle->isChecked () && split->sizes ().last () == 0);
      for (auto const& name : {QStringLiteral ("Blacklist"), QStringLiteral ("Whitelist")})
        {
          auto rows = list->findItems (name + " ·", Qt::MatchStartsWith);
          QCOMPARE (rows.size (), 1);
          list->setCurrentItem (rows.first ());
          QTRY_VERIFY (details->widget ()->minimumSizeHint ().width () <= details->viewport ()->width ());
          QTRY_COMPARE (details->horizontalScrollBar ()->maximum (), 0);
        }
      toggle->click ();
      QTRY_VERIFY (preview->isVisible () && split->sizes ().last () >= preview->minimumHeight ());
      toggle->click ();
      QTRY_VERIFY (!preview->isVisible () && split->sizes ().first () == split->height ());
    });
    dialog_->reject ();

    // Choosing a different layout in the shortcut must leave Settings alone.
    QObject lifetime;
    bool visited = false;
    QTimer::singleShot (0, &lifetime, [&] {
      auto * direct = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      QVERIFY (direct);
      auto close = qScopeGuard ([direct] {direct->reject ();});
      auto * toggle = direct->findChild<QToolButton *> ("decode_rule_preview_toggle");
      QVERIFY (toggle);
      if (toggle->isChecked ()) toggle->click ();
      toggle->click ();
      visited = true;
    });
    configuration_->edit_decode_rules (nullptr);
    QVERIFY (visited);
    loadConfiguration ();
    dialog_->show ();
    visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
      dialog_->resize (1000, 950);
      auto * toggle = editor.findChild<QToolButton *> ("decode_rule_preview_toggle");
      QVERIFY (toggle && toggle->isVisible () && !toggle->isChecked ());
    });
    dialog_->reject ();
  }

  void longConditionButtonsWrapWithinTheDetailsPane ()
  {
    DecodeRulesEditorWidget editor {{}, {}};
    auto * add = editor.findChild<QPushButton *> ("decode_rule_new");
    auto * group = editor.findChild<QPushButton *> ("decode_rule_add_group");
    auto * condition = editor.findChild<QPushButton *> ("decode_rule_add_condition");
    auto * negate = editor.findChild<QPushButton *> ("decode_rule_add_exception");
    auto * details = editor.findChild<QScrollArea *> ();
    QVERIFY (add && group && condition && negate && details);
    add->click ();
    group->click ();
    editor.resize (820, 620);
    editor.show ();
    QTRY_VERIFY (details->viewport ()->width () > 0 && group->isVisible ());

    for (auto name : {"decode_rule_logic", "decode_rule_action_1"})
      {
        auto * combo = editor.findChild<QComboBox *> (name);
        QVERIFY (combo);
        QComboBox natural;
        natural.setFont (combo->font ());
        for (int i = 0; i < combo->count (); ++i) natural.addItem (combo->itemText (i));
        QTRY_VERIFY (combo->width () >= natural.sizeHint ().width ());
      }

    // Simulate translations that fit individually but cannot share a single line.
    int const width = details->viewport ()->width () * 2 / 5;
    for (auto * button : {condition, group, negate}) button->setMinimumWidth (width);
    QTRY_VERIFY (negate->geometry ().top () > condition->geometry ().bottom ());
    for (auto * button : {condition, group, negate})
      {
        auto const x = button->mapTo (details->widget (), QPoint {}).x ();
        QVERIFY (x >= 0 && x + button->width () <= details->viewport ()->width ());
      }
    QVERIFY (!group->geometry ().intersects (negate->geometry ()));
    QVERIFY (!condition->geometry ().intersects (group->geometry ()));
  }

  void conditionPredicatesAreGroupedWithUnifiedHistoryStatusAndRangeUnits ()
  {
    using namespace DecodeRules;
    DecodeRulesEditorWidget editor {{}, {}};
    auto * add = editor.findChild<QPushButton *> ("decode_rule_new");
    QVERIFY (add);
    add->click ();

    auto * field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
    QVERIFY (field);
    QHash<QString, int> groups;
    int group = 0;
    for (int i = 0; i < field->count (); ++i)
      {
        auto const flags = field->model ()->index (i, 0).flags ();
        if (!field->itemData (i).isValid ())
          {
            QVERIFY (!(flags & Qt::ItemIsSelectable));
            ++group;
            continue;
          }
        QVERIFY (flags & Qt::ItemIsEnabled);
        QVERIFY (flags & Qt::ItemIsSelectable);
        QCOMPARE (field->findData (field->itemData (i)), i);
        groups.insert (field->itemText (i), group);
      }
    QCOMPARE (groups.value ("Calling CQ", -1), 0);
    QCOMPARE (groups.value ("Sender callsign (Exact)", -1), 1);
    QCOMPARE (groups.value ("Sender callsign (Regular expression)", -1), 1);
    QCOMPARE (groups.value ("Estimated distance", -1), 2);
    QCOMPARE (groups.value ("Audio frequency", -1), 3);
    QCOMPARE (groups.value ("Sender callsign history", -1), 4);
    QCOMPARE (groups.value ("Sender state or province history", -1), 4);

    // History predicates expose one unified status dropdown instead of Yes/No + criterion.
    field->setCurrentIndex (field->findText ("Sender DXCC entity history"));
    auto * status = editor.findChild<QComboBox *> ("decode_rule_value_1");
    auto * explanation = editor.findChild<QLabel *> ("decode_rule_value_1_explanation");
    QVERIFY (status && explanation && explanation->isHidden ());
    QCOMPARE (status->currentText (), QStringLiteral ("Not worked"));
    QCOMPARE (status->findText ("Not worked or already confirmed (LoTW)"), -1);
    auto condition = [&] { return editor.effective_rules ().first ().definition_.expression_.children_.first ().condition_; };
    QCOMPARE (condition ().history_.criterion_, HistoryQuery::Criterion::Worked);
    QCOMPARE (condition ().values_, QStringList {"false"});
    status->setCurrentText ("Confirmed via LoTW");
    QCOMPARE (condition ().history_.criterion_, HistoryQuery::Criterion::Confirmed);
    QCOMPARE (condition ().values_, QStringList {"true"});
    QCOMPARE (condition ().history_.confirmation_policy_.id_, QStringLiteral ("lotw-only"));
    status->setCurrentText ("Not confirmed via LoTW");
    QCOMPARE (condition ().history_.criterion_, HistoryQuery::Criterion::Confirmed);
    QCOMPARE (condition ().values_, QStringList {"false"});
    QVERIFY (!explanation->isHidden ());
    auto const no_confirmation = explanation->text ();
    QVERIFY (!no_confirmation.isEmpty ());
    status->setCurrentText ("Worked but unconfirmed (LoTW)");
    QVERIFY (!explanation->isHidden () && !explanation->text ().isEmpty ());
    QVERIFY (explanation->text () != no_confirmation);
    QCOMPARE (condition ().history_.criterion_, HistoryQuery::Criterion::WorkedUnconfirmed);
    QCOMPARE (condition ().values_, QStringList {"true"});

    // Two-bound range predicates show a "to" separator and unit suffixes.
    field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
    QVERIFY (field);
    field->setCurrentIndex (field->findText ("Audio frequency"));
    auto * min_hz = editor.findChild<QDoubleSpinBox *> ("decode_rule_value_1");
    auto * to_label = editor.findChild<QLabel *> ("decode_rule_value_1_to");
    auto * max_hz = editor.findChild<QDoubleSpinBox *> ("decode_rule_value_1_maximum");
    QVERIFY (min_hz && to_label && max_hz);
    QCOMPARE (to_label->text (), QStringLiteral ("to"));
    QCOMPARE (min_hz->suffix (), QStringLiteral (" Hz"));
    QCOMPARE (max_hz->suffix (), QStringLiteral (" Hz"));

    field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
    field->setCurrentIndex (field->findText ("SNR is at least"));
    auto * min_snr = editor.findChild<QDoubleSpinBox *> ("decode_rule_value_1");
    QVERIFY (min_snr && !editor.findChild<QLabel *> ("decode_rule_value_1_to"));
    QCOMPARE (min_snr->suffix (), QStringLiteral (" dB"));
  }

  void legacyNegativeWorkedUnconfirmedSurvivesEditing ()
  {
    using namespace DecodeRules;
    Expression match;
    match.kind_ = Expression::Kind::Predicate;
    match.condition_.field_ = Field::History;
    match.condition_.operator_ = Operator::EqualsAny;
    match.condition_.values_ << "false";
    auto& history = match.condition_.history_;
    history.criterion_ = HistoryQuery::Criterion::WorkedUnconfirmed;
    history.confirmation_policy_ = {"lotw-only", {"LoTW"}};
    history.band_selector_.kind_ = ScopeSelector::Kind::CurrentReception;
    PolicyRule rule;
    rule.definition_.id_ = "legacy";
    rule.definition_.name_ = "Existing rule";
    rule.definition_.mode_ = PatternMode::Structured;
    rule.definition_.expression_ = {Expression::Kind::All, {}, {match}};
    rule.actions_ = {{"notify", PolicyActionKind::Notify, ActionScope::Decode, "Wanted", {}}};
    auto const initial = load_decode_rule_profile (*settings_);
    QVERIFY (save_decode_rule_profile (*settings_, {rule}, initial.builtins));

    for (bool edit : {true, false})
      {
        loadConfiguration ();
        dialog_->show ();
        visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
          auto * status = editor.findChild<QComboBox *> ("decode_rule_value_1");
          auto * name = editor.findChild<QLineEdit *> ("decode_rule_name");
          QVERIFY (status && name);
          QString const legacy {"Not worked or already confirmed (LoTW)"};
          QCOMPARE (status->currentText (), legacy);
          if (edit)
            {
              name->setText ("Renamed rule");
              status->setCurrentText ("Worked");
              status->setCurrentText (legacy);
            }
          QCOMPARE (name->text (), QStringLiteral ("Renamed rule"));
          auto const saved = editor.effective_rules ().first ().definition_.expression_.children_.first ().condition_;
          QCOMPARE (saved.values_, QStringList {"false"});
          QVERIFY (saved.history_ == history);
        });
        if (edit) dialog_->accept ();
        else dialog_->reject ();
      }
  }

  void decodeRulesPreviewAndCommitThroughSettings ()
  {
    loadConfiguration ();
    QVERIFY (!configuration_->decode_rule_policy ());

    DecodeRules::EditorSample sample;
    sample.label = "Recent rule test decode";
    sample.context.message_ = "CQ K2ABC FN42";
    DecodeRules::CallCandidate sender;
    sender.is_target_ = true;
    sender.full_callsign_ = "K2ABC";
    sender.call_start_ = 3;
    sender.call_length_ = 5;
    sample.context.calls_ << sender;
    configuration_->set_decode_rule_samples ([sample] {return QList<DecodeRules::EditorSample> {sample};});

    auto visitEditor = [&] () {
      dialog_->show ();
      visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
        auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
        auto * addRule = editor.findChild<QPushButton *> ("decode_rule_new");
        auto * addAction = editor.findChild<QPushButton *> ("decode_rule_add_action");
        auto * name = editor.findChild<QLineEdit *> ("decode_rule_name");
        auto * samples = editor.findChild<QComboBox *> ("decode_rule_sample");
        auto * preview = editor.findChild<QTextBrowser *> ("decode_rule_preview");
        QVERIFY (list && addRule && addAction && name && samples && preview);
        auto const starting_count = list->count ();
        addRule->click ();
        QCOMPARE (list->count (), starting_count + 2);
        QCOMPARE (list->item (0)->text (), QStringLiteral ("Custom rules"));
        QVERIFY (!list->item (0)->flags ().testFlag (Qt::ItemIsSelectable));
        QVERIFY (!editor.is_valid ());
        name->selectAll ();
        QTest::keyClicks (name, "Wanted test rule");
        auto * value = editor.findChild<QLineEdit *> ("decode_rule_value_1");
        QVERIFY (value);
        QTest::keyClicks (value, "K2ABC");
        addAction->click ();
        int const selected = samples->findText (sample.label);
        QVERIFY (selected >= 0);
        samples->setCurrentIndex (selected);
        QVERIFY (preview->toPlainText ().contains ("K2ABC"));
        QVERIFY (preview->toPlainText ().contains ("Wanted"));
        QVERIFY (!configuration_->decode_rule_policy ());
        QVERIFY (editor.is_valid ());
      });
    };

    // An incomplete custom rule blocks Settings OK and jumps to Colors & Alerts.
    visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
      auto * addRule = editor.findChild<QPushButton *> ("decode_rule_new");
      QVERIFY (addRule);
      addRule->click ();
      QVERIFY (!editor.is_valid ());
    });
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    QVERIFY (tabs);
    tabs->setCurrentIndex (0);
    QTimer::singleShot (0, [] {
      if (auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ())) modal->accept ();
    });
    dialog_->accept ();
    QCOMPARE (tabs->currentWidget ()->objectName (), QString {"decode_rules_tab"});
    QVERIFY (!configuration_->decode_rule_policy ());
    dialog_->reject ();

    visitEditor ();
    QVERIFY (!configuration_->decode_rule_policy ());
    dialog_->reject ();
    QVERIFY (!settings_->contains ("Configuration/DecodeRules"));
    visitEditor ();
    dialog_->accept ();
    QVERIFY (configuration_->decode_rule_policy ());
    loadConfiguration ();
    auto const policy = configuration_->decode_rule_policy ();
    QVERIFY (policy);
    auto const effects = DecodeRules::editor_rule_effects (DecodeRules::evaluate_editor_rules (*policy, sample.context));
    QCOMPARE (effects.alert, QString {"Wanted"});
    QVERIFY (effects.sender_background.isValid ());
  }

  void decodeRulesWatchlistIsSharedBySettingsAndDirectEditor ()
  {
    using namespace DecodeRules;
    loadConfiguration ();

    EditorSample sample;
    sample.label = QStringLiteral ("Station in a watched DXCC and band");
    sample.context.message_ = QStringLiteral ("CQ K2ABC FN42");
    sample.context.band_ = QStringLiteral ("6m");
    CallCandidate sender;
    sender.is_target_ = true;
    sender.full_callsign_ = QStringLiteral ("K2ABC");
    sender.dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, QStringLiteral ("K")};
    sample.context.calls_ << sender;
    auto other_band = sample;
    other_band.label = QStringLiteral ("Same station on the other watched band");
    other_band.context.band_ = QStringLiteral ("20m");
    configuration_->set_decode_rule_samples ([sample, other_band] {return QList<EditorSample> {sample, other_band};});
    dialog_->show ();

    QString saved_id;
    visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
      auto * manage = editor.findChild<QAction *> ("decode_rule_watchlists");
      QVERIFY (manage);
      QObject lifetime;
      QTimer::singleShot (0, &lifetime, [&] {
        auto * manager = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        QVERIFY (manager);
        auto close_manager = qScopeGuard ([manager] {if (manager->isVisible ()) manager->reject ();});
        QCOMPARE (manager->objectName (), QStringLiteral ("decode_rule_watchlist_manager"));
        auto * add = manager->findChild<QPushButton *> ("decode_rule_watchlist_add");
        auto * list = manager->findChild<QListWidget *> ();
        QVERIFY (add && list);
        QVERIFY (list->count () == 0);
        QTimer::singleShot (0, &lifetime, [] {
          auto * item_dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
          QVERIFY (item_dialog);
          auto close_item = qScopeGuard ([item_dialog] {if (item_dialog->isVisible ()) item_dialog->reject ();});
          QCOMPARE (item_dialog->objectName (), QStringLiteral ("decode_rule_watchlist_editor"));
          auto * name = item_dialog->findChild<QLineEdit *> ("decode_rule_watchlist_name");
          auto * slots_editor = item_dialog->findChild<QPlainTextEdit *> ("decode_rule_watchlist_slots");
          auto * buttons = item_dialog->findChild<QDialogButtonBox *> ();
          QVERIFY (name && slots_editor && buttons);
          name->setText (QStringLiteral ("Band openings"));
          slots_editor->setPlainText (QStringLiteral ("K 6m\nDL 20m"));
          buttons->button (QDialogButtonBox::Ok)->click ();
          QCOMPARE (item_dialog->result (), int (QDialog::Accepted));
        });
        add->click ();
        QCOMPARE (list->count (), 1);
        QCOMPARE (list->item (0)->text (), QStringLiteral ("Band openings"));
        manager->accept ();
      });
      manage->trigger ();
      QCOMPARE (editor.builtins ().watchlists.size (), 1);
      auto const watchlist = editor.builtins ().watchlists.first ();
      saved_id = watchlist.id_;
      QVERIFY (!saved_id.isEmpty ());
      auto const paired_slots = QList<BandSlot> {{QStringLiteral ("K"), QStringLiteral ("6m")},
                                                 {QStringLiteral ("DL"), QStringLiteral ("20m")}};
      QVERIFY (watchlist.slots_ == paired_slots);

      auto * new_rule = editor.findChild<QPushButton *> ("decode_rule_new");
      auto * name = editor.findChild<QLineEdit *> ("decode_rule_name");
      auto * samples = editor.findChild<QComboBox *> ("decode_rule_sample");
      auto * preview = editor.findChild<QTextBrowser *> ("decode_rule_preview");
      QVERIFY (new_rule && name && samples && preview);
      new_rule->click ();
      name->setText (QStringLiteral ("Band slot highlight"));
      auto * field = editor.findChild<QComboBox *> ("decode_rule_condition_1");
      QVERIFY (field && field->findText (QStringLiteral ("Sender is on watchlist")) >= 0);
      field->setCurrentIndex (field->findText (QStringLiteral ("Sender is on watchlist")));
      auto * selection = editor.findChild<QComboBox *> ("decode_rule_value_1");
      QVERIFY (selection && selection->findData (saved_id) >= 0);
      selection->setCurrentIndex (selection->findData (saved_id));
      QVERIFY (editor.is_valid ());
      QVERIFY (samples->findText (sample.label) >= 0 && samples->findText (other_band.label) >= 0);
      samples->setCurrentIndex (samples->findText (sample.label));
      QVERIFY (preview->toPlainText ().contains (QStringLiteral ("Selected rule matches.")));
      samples->setCurrentIndex (samples->findText (other_band.label));
      QVERIFY (preview->toPlainText ().contains (QStringLiteral ("Selected rule does not match.")));
    });
    dialog_->accept ();

    loadConfiguration ();
    QCOMPARE (configuration_->builtin_decode_rules ().watchlists.size (), 1);
    QCOMPARE (configuration_->builtin_decode_rules ().watchlists.first ().id_, saved_id);
    QObject lifetime;
    bool direct_checked {false};
    QTimer::singleShot (0, &lifetime, [&] {
      auto * direct = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      QVERIFY (direct);
      auto close = qScopeGuard ([direct] {if (direct->isVisible ()) direct->reject ();});
      auto * rules = direct->findChild<QListWidget *> ("decode_rule_list");
      auto * all_view = direct->findChild<QAbstractButton *> ("decode_rule_view_all");
      QVERIFY (rules && all_view);
      all_view->click ();
      auto const authored = rules->findItems (QStringLiteral ("Band slot highlight ·"), Qt::MatchStartsWith);
      QCOMPARE (authored.size (), 1);
      rules->setCurrentItem (authored.first ());
      auto * selection = direct->findChild<QComboBox *> ("decode_rule_value_1");
      QVERIFY (selection);
      QCOMPARE (selection->currentData ().toString (), saved_id);
      QCOMPARE (selection->currentText (), QStringLiteral ("Band openings"));
      direct_checked = true;
    });
    configuration_->edit_decode_rules (nullptr);
    QVERIFY (direct_checked);
  }

  void watchlistDeletionRequiresRemovingAllReferences ()
  {
    using namespace DecodeRules;
    BuiltinRuleSettings builtins;
    builtins.watchlists = {{"dx", "DX", {}, {}, {}, {}}};
    Expression match;
    match.kind_ = Expression::Kind::Predicate;
    match.condition_.field_ = Field::Watchlist;
    match.condition_.operator_ = Operator::EqualsAny;
    match.condition_.values_ = QStringList {"dx"};
    PolicyRule active;
    active.definition_.id_ = "active";
    active.definition_.name_ = "Active alert";
    active.definition_.mode_ = PatternMode::Structured;
    active.definition_.expression_ = {Expression::Kind::All, {}, {match}};
    active.actions_ = {{"notify", PolicyActionKind::Notify, ActionScope::Decode, "Wanted", {}}};
    auto disabled = active;
    disabled.definition_.id_ = "inactive";
    disabled.definition_.name_ = "Disabled alert";
    disabled.definition_.enabled_ = false;
    disabled.definition_.expression_ = {Expression::Kind::Any, {}, {{Expression::Kind::Not, {}, {match}}}};
    DecodeRulesEditorWidget editor {{active, disabled}, {}, nullptr, builtins};
    auto * manage = editor.findChild<QAction *> ("decode_rule_watchlists");
    auto * remove_rule = editor.findChild<QPushButton *> ("decode_rule_delete");
    QVERIFY (manage && remove_rule);
    for (int count = 2; count >= 0; --count)
      {
        QObject lifetime;
        QTimer::singleShot (0, &lifetime, [&] {
          auto * manager = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
          QVERIFY (manager);
          auto close = qScopeGuard ([manager] {if (manager->isVisible ()) manager->reject ();});
          auto * remove = manager->findChild<QPushButton *> ("decode_rule_watchlist_delete");
          auto * dependencies = manager->findChild<QPlainTextEdit *> ("decode_rule_watchlist_dependencies");
          auto * list = manager->findChild<QListWidget *> ();
          QVERIFY (remove && dependencies && list);
          remove->click ();
          QCOMPARE (list->count (), count ? 1 : 0);
          QCOMPARE (dependencies->isVisible (), count != 0);
          QCOMPARE (dependencies->toPlainText ().contains ("Active alert"), count == 2);
          QCOMPARE (dependencies->toPlainText ().contains ("Disabled alert"), count > 0);
          manager->accept ();
        });
        manage->trigger ();
        if (count)
          answerDeletePrompt (remove_rule, count == 2 ? "Active alert" : "Disabled alert", QMessageBox::DestructiveRole);
      }
    QVERIFY (editor.builtins ().watchlists.isEmpty ());

    builtins.watchlists.first ().id_ = "new-id";
    DecodeRulesDialog repair {{active}, {}, nullptr, builtins};
    auto * ok = repair.findChild<QPushButton *> ("decode_rule_ok");
    auto * selection = repair.findChild<QComboBox *> ("decode_rule_value_1");
    QVERIFY (ok && selection);
    QVERIFY (!ok->isEnabled ());
    QCOMPARE (selection->currentText (), QStringLiteral ("Missing watchlist"));
    selection->setCurrentIndex (selection->findData ("new-id"));
    QVERIFY (ok->isEnabled ());
  }

  void continentsCheckboxRequiresASelection ()
  {
    loadConfiguration ();
    DecodeRulesEditorWidget editor {{}, {}, nullptr, configuration_->builtin_decode_rules ()};
    auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
    QVERIFY (list);

    // Continents has no misleading checkbox until at least one continent is selected.
    auto const rows = list->findItems ("Continents", Qt::MatchStartsWith);
    QCOMPARE (rows.size (), 1);
    auto * continents = rows.first ();
    QVERIFY (!continents->flags ().testFlag (Qt::ItemIsUserCheckable));
    QVERIFY (!continents->data (Qt::CheckStateRole).isValid ());

    list->setCurrentItem (continents);
    auto * eu = editor.findChild<QCheckBox *> ("decode_rule_builtin_HideEU");
    QVERIFY (eu && !eu->isChecked ());
    eu->click ();
    QVERIFY (continents->flags ().testFlag (Qt::ItemIsUserCheckable));
    QCOMPARE (continents->checkState (), Qt::Checked);

    // 1-click toggling off remembers EU while keeping the checkbox; unchecking EU manually removes it again.
    continents->setCheckState (Qt::Unchecked);
    QVERIFY (continents->flags ().testFlag (Qt::ItemIsUserCheckable));
    QCOMPARE (continents->checkState (), Qt::Unchecked);
    continents->setCheckState (Qt::Checked);
    QCOMPARE (continents->checkState (), Qt::Checked);
    eu = editor.findChild<QCheckBox *> ("decode_rule_builtin_HideEU");
    QVERIFY (eu && eu->isChecked ());
    eu->click ();
    QVERIFY (!continents->flags ().testFlag (Qt::ItemIsUserCheckable));
    QVERIFY (!continents->data (Qt::CheckStateRole).isValid ());
  }

  void deletingCustomRuleRequiresExplicitConfirmation ()
  {
    DecodeRulesEditorWidget editor {{}, {}};
    auto * add = editor.findChild<QPushButton *> ("decode_rule_new");
    auto * remove = editor.findChild<QPushButton *> ("decode_rule_delete");
    auto * name = editor.findChild<QLineEdit *> ("decode_rule_name");
    QVERIFY (add && remove && name);
    add->click ();
    auto const title = QStringLiteral ("<b>Wanted</b> & DX");
    name->setText (title);
    auto const before = editor.effective_rules ();
    QCOMPARE (before.size (), 1);
    answerDeletePrompt (remove, title, QMessageBox::RejectRole);
    QVERIFY (editor.effective_rules () == before);
    answerDeletePrompt (remove, title, QMessageBox::DestructiveRole);
    QVERIFY (editor.effective_rules ().isEmpty ());
  }

  void wantedListConversionRequiresRepresentableEntries ()
  {
    settings_->setValue ("Configuration/HighlightOrangeCallsigns", "LONG;DX,POTA");
    loadConfiguration ();
    visitDecodeRuleEditor ([] (DecodeRulesEditorWidget& editor) {
      auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
      QVERIFY (list);
      auto const rows = list->findItems ("Highlight orange", Qt::MatchStartsWith);
      QCOMPARE (rows.size (), 1);
      list->setCurrentItem (rows.first ());
      auto * raw = editor.findChild<QPlainTextEdit *> ("decode_rule_text_HighlightOrangeCallsigns");
      auto * convert = editor.findChild<QPushButton *> ("decode_rule_convert_HighlightOrangeCallsigns");
      QVERIFY (raw && convert);
      QVERIFY (!convert->isEnabled ());
      QCOMPARE (editor.builtins ().text ("HighlightOrangeCallsigns"), QStringLiteral ("LONG;DX,POTA"));
      for (auto input : {"K*,POTA", "!KH6,POTA", "W1AW\nK1ABC,POTA"})
        {
          raw->setPlainText (input);
          QVERIFY (!convert->isEnabled ());
          QCOMPARE (editor.builtins ().text ("HighlightOrangeCallsigns"), QString::fromLatin1 (input));
        }

      QString const pattern {"K*;!KH6!KL!,DX,POTA"};
      raw->setPlainText (pattern);
      QVERIFY (convert->isEnabled ());
      convert->click ();
      auto * calls = editor.findChild<QPlainTextEdit *> ("decode_rule_wanted_calls_HighlightOrangeCallsigns");
      auto * prefixes = editor.findChild<QPlainTextEdit *> ("decode_rule_wanted_prefixes_HighlightOrangeCallsigns");
      auto * exclusions = editor.findChild<QPlainTextEdit *> ("decode_rule_wanted_exclusions_HighlightOrangeCallsigns");
      QVERIFY (calls && prefixes && exclusions);
      QCOMPARE (calls->toPlainText (), QStringLiteral ("DX\nPOTA"));
      QCOMPARE (prefixes->toPlainText (), QStringLiteral ("K*"));
      QCOMPARE (exclusions->toPlainText (), QStringLiteral ("KH6\nKL"));
      QCOMPARE (editor.builtins ().text ("HighlightOrangeCallsigns"), pattern);
    });
  }

  void invalidWantedEntriesStayEditableWithoutChangingThePattern ()
  {
    settings_->setValue ("Configuration/HighlightBlueCallsigns", "W1AW,");
    loadConfiguration ();
    DecodeRulesDialog dialog {{}, {}, nullptr, configuration_->builtin_decode_rules ()};
    auto * list = dialog.findChild<QListWidget *> ("decode_rule_list");
    auto * ok = dialog.findChild<QPushButton *> ("decode_rule_ok");
    QVERIFY (list && ok && ok->isEnabled ());
    auto const blue = list->findItems ("Highlight blue", Qt::MatchStartsWith);
    auto const orange = list->findItems ("Highlight orange", Qt::MatchStartsWith);
    QCOMPARE (blue.size (), 1);
    QCOMPARE (orange.size (), 1);
    list->setCurrentItem (blue.first ());
    auto * calls = dialog.findChild<QPlainTextEdit *> ("decode_rule_wanted_calls_HighlightBlueCallsigns");
    QVERIFY (calls);
    for (auto input : {"K*", "DL;", "!KH6!"})
      {
        calls->setPlainText (input);
        QVERIFY (!ok->isEnabled ());
        QCOMPARE (dialog.builtins ().text ("HighlightBlueCallsigns"), QStringLiteral ("W1AW,"));
      }
    list->setCurrentItem (orange.first ());
    QVERIFY (!ok->isEnabled ());
    list->setCurrentItem (blue.first ());
    calls = dialog.findChild<QPlainTextEdit *> ("decode_rule_wanted_calls_HighlightBlueCallsigns");
    auto * prefixes = dialog.findChild<QPlainTextEdit *> ("decode_rule_wanted_prefixes_HighlightBlueCallsigns");
    auto * exclusions = dialog.findChild<QPlainTextEdit *> ("decode_rule_wanted_exclusions_HighlightBlueCallsigns");
    QVERIFY (calls && prefixes && exclusions);
    QCOMPARE (calls->toPlainText (), QStringLiteral ("!KH6!"));
    calls->setPlainText ("POTA");
    QVERIFY (ok->isEnabled ());
    prefixes->setPlainText ("LONG");
    QVERIFY (!ok->isEnabled ());
    prefixes->setPlainText ("K*");
    QVERIFY (ok->isEnabled ());
    exclusions->setPlainText ("!KH6!");
    QVERIFY (!ok->isEnabled ());
    dialog.accept ();
    QCOMPARE (dialog.result (), int (QDialog::Rejected));
    exclusions->setPlainText ("KH6");
    QVERIFY (ok->isEnabled ());
    QCOMPARE (dialog.builtins ().text ("HighlightBlueCallsigns"), QStringLiteral ("POTA,K*;!KH6!"));
  }

  void directRuleEditingSupportsDecoupledWantedAndStructuredLists ()
  {
    settings_->setValue ("Configuration/alert_Wanted", true);
    settings_->setValue ("Configuration/HighlightOrangeCallsigns", "W1AW !K2ABC CQ-DX");
    loadConfiguration ();
    // Migrating a disabled legacy list must not unexpectedly enable its Wanted alert.
    QVERIFY (!configuration_->builtin_decode_rules ().enabled ("HighlightBlue"));
    QVERIFY (!configuration_->builtin_decode_rules ().enabled ("WantedBlue"));

    for (bool apply : {false, true})
      {
        QObject lifetime;
        QTimer::singleShot (0, &lifetime, [&] {
          auto * editor = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
          QVERIFY (editor);
          auto close = qScopeGuard ([editor] {if (editor->isVisible ()) editor->reject ();});
          auto * highlights_view = editor->findChild<QAbstractButton *> ("decode_rule_view_highlights");
          auto * list = editor->findChild<QListWidget *> ("decode_rule_list");
          QVERIFY (highlights_view && list);
          highlights_view->click ();
          auto const blue = list->findItems ("Highlight blue", Qt::MatchStartsWith);
          QCOMPARE (blue.size (), 1);
          list->setCurrentItem (blue.first ());
          auto * highlight = editor->findChild<QCheckBox *> ("decode_rule_builtin_HighlightBlue");
          auto * wanted = editor->findChild<QCheckBox *> ("decode_rule_builtin_WantedBlue");
          auto * calls = editor->findChild<QPlainTextEdit *> ("decode_rule_wanted_calls_HighlightBlueCallsigns");
          auto * prefixes = editor->findChild<QPlainTextEdit *> ("decode_rule_wanted_prefixes_HighlightBlueCallsigns");
          auto * exclusions = editor->findChild<QPlainTextEdit *> ("decode_rule_wanted_exclusions_HighlightBlueCallsigns");
          auto * parsed = editor->findChild<QLabel *> ("decode_rule_parsed_HighlightBlueCallsigns");
          QVERIFY (highlight && wanted && calls && prefixes && exclusions && parsed);
          QVERIFY (!highlight->isChecked () && wanted->isEnabled () && !wanted->isChecked ());

          // Wanted alert works independently of highlighting.
          wanted->click ();
          QVERIFY (!highlight->isChecked () && wanted->isChecked () && blue.first ()->text ().contains ("Alert"));

          // Structured pasteable fields serialize cleanly without manual ;/! punctuation.
          calls->setPlainText ("w1aw fn42, pota");
          prefixes->setPlainText ("k* dl");
          exclusions->setPlainText ("kh6, kl");
          QVERIFY (parsed->text ().contains ("2 callsigns/grids"));
          QVERIFY (parsed->text ().contains ("1 directional CQ (POTA)"));
          QVERIFY (parsed->text ().contains ("2 prefixes"));
          QVERIFY (parsed->text ().contains ("2 exclusions"));

          // Non-canonical legacy pattern opens safely in raw fallback mode.
          auto const orange = list->findItems ("Highlight orange", Qt::MatchStartsWith);
          QCOMPARE (orange.size (), 1);
          list->setCurrentItem (orange.first ());
          auto * raw_orange = editor->findChild<QPlainTextEdit *> ("decode_rule_text_HighlightOrangeCallsigns");
          QVERIFY (raw_orange && raw_orange->toPlainText () == QStringLiteral ("W1AW !K2ABC CQ-DX"));

          if (apply) editor->accept ();
        });
        QCOMPARE (configuration_->edit_decode_rules (nullptr), apply);
        QCOMPARE (configuration_->builtin_decode_rules ().enabled ("WantedBlue"), apply);
        QVERIFY (!configuration_->builtin_decode_rules ().enabled ("HighlightBlue"));
      }
    loadConfiguration ();
    QVERIFY (!configuration_->builtin_decode_rules ().enabled ("HighlightBlue"));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("WantedBlue"));
    QCOMPARE (configuration_->builtin_decode_rules ().text ("HighlightBlueCallsigns"),
              QStringLiteral ("W1AW,FN42,POTA,K*;DL;!KH6!KL!"));
    QVERIFY (!configuration_->highlighting_rule_items ().isEmpty ());
    QCOMPARE (configuration_->highlighting_rule_items ().first ().color_, DecodeRules::Color::None);
    QVERIFY (configuration_->highlighting_rule_items ().first ().wanted_);
    QVERIFY (!settings_->contains ("Configuration/HighlightBlue"));
  }

  void customHighlightScopeDecodeFontAndHiddenPreview ()
  {
    QFont const custom_font {"Courier", 13};
    settings_->setValue ("Configuration/DecodedTextFont", custom_font.toString ());
    loadConfiguration ();
    QCOMPARE (configuration_->decoded_text_font ().pointSize (), 13);

    {
      QObject lifetime;
      QTimer::singleShot (0, &lifetime, [&] {
        auto * editor = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        QVERIFY (editor);
        auto close = qScopeGuard ([editor] {if (editor->isVisible ()) editor->reject ();});
        auto * manage = editor->findChild<QToolButton *> ("decode_rule_manage");
        auto * presets = editor->findChild<QMenu *> ("decode_rule_color_presets");
        auto * add_rule = editor->findChild<QPushButton *> ("decode_rule_new");
        auto * name = editor->findChild<QLineEdit *> ("decode_rule_name");
        auto * preview = editor->findChild<QTextBrowser *> ("decode_rule_preview");
        auto * show_hidden = editor->findChild<QCheckBox *> ("decode_rule_preview_show_hidden");
        auto * ok = editor->findChild<QPushButton *> ("decode_rule_ok");
        QVERIFY (manage && manage->text () == "Manage");
        QVERIFY (presets && presets->title () == "Built-in Color Presets");
        QVERIFY (add_rule && name && preview && show_hidden && ok);

        add_rule->click ();
        auto * field = editor->findChild<QComboBox *> ("decode_rule_condition_1");
        QVERIFY (field);
        name->selectAll ();
        QTest::keyClicks (name, "Whole row 6m");
        auto * value = editor->findChild<QLineEdit *> ("decode_rule_value_1");
        QVERIFY (value);
        QTest::keyClicks (value, "W1AW");

        // Switch highlight scope to Whole decode row and verify editing conditions keeps it sticky.
        auto * scope = editor->findChild<QComboBox *> ("decode_rule_highlight_scope_1");
        QVERIFY (scope && scope->currentData ().toString () == "sender");
        scope->setCurrentIndex (scope->findData ("row"));
        scope = editor->findChild<QComboBox *> ("decode_rule_highlight_scope_1");
        QVERIFY (scope && scope->currentData ().toString () == "row");
        field->setCurrentIndex (field->findText ("Sender callsign (Exact)"));
        auto * call_list = editor->findChild<QPlainTextEdit *> ("decode_rule_value_1");
        QVERIFY (call_list);
        call_list->setPlainText ("W1AW");
        scope = editor->findChild<QComboBox *> ("decode_rule_highlight_scope_1");
        QVERIFY (scope && scope->currentData ().toString () == "row");

        // Preview uses the configured decode font and renders the full formatted Band Activity line.
        QVERIFY (preview->toPlainText ().contains ("123456 -13  0.2 1000 ~  CQ W1AW FN31"));
        QVERIFY (preview->toPlainText ().contains ("Row background from Whole row 6m."));
        auto const row_cursor = preview->document ()->find ("123456 -13");
        QVERIFY (!row_cursor.isNull ());
        QCOMPARE (row_cursor.charFormat ().font ().pointSize (), 13);
        QCOMPARE (row_cursor.charFormat ().background ().color (), QColor {"#ffd76b"});

        // Add Hide action to verify Show colors if visible toggle on hidden decodes.
        auto * add_action = editor->findChild<QPushButton *> ("decode_rule_add_action");
        QVERIFY (add_action);
        add_action->click ();
        auto * second_kind = editor->findChild<QComboBox *> ("decode_rule_action_2");
        QVERIFY (second_kind);
        second_kind->setCurrentIndex (second_kind->findText ("Hide from Band Activity"));
        QVERIFY (preview->toPlainText ().contains ("Hidden in Band Activity"));
        QVERIFY (!show_hidden->isHidden ());
        QVERIFY (!show_hidden->isChecked ());
        QCOMPARE (preview->document ()->find ("123456 -13").charFormat ().background ().style (), Qt::NoBrush);
        show_hidden->setChecked (true);
        QCOMPARE (preview->document ()->find ("123456 -13").charFormat ().background ().color (), QColor {"#ffd76b"});
        QVERIFY (preview->toPlainText ().contains ("Showing colors as the row would appear if visible."));

        // Remove Hide action and test Clear on the only color channel disables OK while keeping preview live.
        second_kind = editor->findChild<QComboBox *> ("decode_rule_action_2");
        QVERIFY (second_kind);
        for (auto * btn : second_kind->parentWidget ()->findChildren<QPushButton *> ())
          if (btn->text () == QStringLiteral ("−")) { btn->click (); break; }
        auto * bg_clear = editor->findChild<QPushButton *> ("decode_rule_color_clear_1");
        QVERIFY (bg_clear && bg_clear->isEnabled ());
        bg_clear->click ();
        QVERIFY (!ok->isEnabled ());
        QVERIFY (preview->toPlainText ().contains ("123456 -13  0.2 1000 ~  CQ W1AW FN31"));
        QVERIFY (!preview->toPlainText ().contains ("Row background from Whole row 6m."));
        QVERIFY (preview->toPlainText ().contains ("Rules without an action are omitted from this preview."));

        // Re-adding a Highlight action restores a valid row highlight for save.
        auto * first_kind = editor->findChild<QComboBox *> ("decode_rule_action_1");
        QVERIFY (first_kind);
        first_kind->setCurrentIndex (first_kind->findText ("Play alert"));
        first_kind = editor->findChild<QComboBox *> ("decode_rule_action_1");
        first_kind->setCurrentIndex (first_kind->findText ("Highlight"));
        scope = editor->findChild<QComboBox *> ("decode_rule_highlight_scope_1");
        scope->setCurrentIndex (scope->findData ("row"));
        QVERIFY (ok->isEnabled ());
        editor->accept ();
      });
      QVERIFY (configuration_->edit_decode_rules (nullptr));
    }

    // Verify v2 row-highlight rule persisted cleanly across reload.
    loadConfiguration ();
    auto const * policy = configuration_->decode_rule_policy ();
    QVERIFY (policy);
    DecodeRules::DecodeContext context;
    context.message_ = "CQ W1AW FN31";
    DecodeRules::CallCandidate sender;
    sender.is_target_ = true;
    sender.full_callsign_ = sender.callsign_ = "W1AW";
    context.calls_ << sender;
    auto const effects = DecodeRules::editor_rule_effects (DecodeRules::evaluate_editor_rules (*policy, context));
    QCOMPARE (effects.row_background, QColor {"#ffd76b"});
    QVERIFY (!effects.sender_background.isValid ());

    // Verify two same-scope Sender Highlight actions keep their foreground attached to the second group,
    // and clearing the last color on a rule that still has an alert allows immediate one-click Apply.
    using namespace DecodeRules;
    PolicyRule two_highlights;
    two_highlights.definition_.id_ = "two-sender-highlights";
    two_highlights.definition_.name_ = "Two sender highlights";
    two_highlights.definition_.mode_ = PatternMode::Structured;
    Expression cond;
    cond.kind_ = Expression::Kind::Predicate;
    cond.condition_.field_ = Field::Message;
    cond.condition_.operator_ = Operator::ContainsToken;
    cond.condition_.values_ << "W1AW";
    two_highlights.definition_.expression_ = {Expression::Kind::All, {}, {cond}};
    two_highlights.actions_ = {
      {"bg1", PolicyActionKind::Background, ActionScope::Decode, "sender", QColor {"#ffff0000"}},
      {"bg2", PolicyActionKind::Background, ActionScope::Decode, "sender", QColor {"#ff0000ff"}},
      {"fg2", PolicyActionKind::Foreground, ActionScope::Decode, "sender", QColor {"#ff00ff88"}},
      {"alert", PolicyActionKind::Notify, ActionScope::Decode, "Wanted", {}},
    };
    QVERIFY (save_decode_rule_profile (*settings_, {two_highlights}, configuration_->builtin_decode_rules ()));
    loadConfiguration ();

    {
      QObject lifetime;
      QTimer::singleShot (0, &lifetime, [&] {
        auto * editor = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        QVERIFY (editor);
        auto close = qScopeGuard ([editor] {if (editor->isVisible ()) editor->reject ();});
        auto * all_view = editor->findChild<QAbstractButton *> ("decode_rule_view_all");
        auto * list = editor->findChild<QListWidget *> ("decode_rule_list");
        auto * ok = editor->findChild<QPushButton *> ("decode_rule_ok");
        QVERIFY (all_view && list && ok);
        all_view->click ();
        auto const rows = list->findItems ("Two sender highlights ·", Qt::MatchStartsWith);
        QCOMPARE (rows.size (), 1);
        list->setCurrentItem (rows.first ());

        auto * fg1 = editor->findChild<QPushButton *> ("decode_rule_foreground_1");
        auto * fg2 = editor->findChild<QPushButton *> ("decode_rule_foreground_2");
        auto * clear_bg2 = editor->findChild<QPushButton *> ("decode_rule_color_clear_2");
        QVERIFY (fg1 && fg1->text ().contains ("Unset"));
        QVERIFY (fg2 && fg2->text ().contains ("#00ff88"));
        QVERIFY (clear_bg2 && clear_bg2->isEnabled ());

        // Clearing the second highlight's background must keep its foreground on the second card, not merge it into the first.
        clear_bg2->click ();
        fg1 = editor->findChild<QPushButton *> ("decode_rule_foreground_1");
        fg2 = editor->findChild<QPushButton *> ("decode_rule_foreground_2");
        auto * bg2 = editor->findChild<QPushButton *> ("decode_rule_color_2");
        QVERIFY (fg1 && fg1->text ().contains ("Unset"));
        QVERIFY (bg2 && bg2->text ().contains ("Unset"));
        QVERIFY (fg2 && fg2->text ().contains ("#00ff88"));

        // Removing the first Highlight action must preserve the second action's foreground.
        auto * first_kind = editor->findChild<QComboBox *> ("decode_rule_action_1");
        QVERIFY (first_kind);
        for (auto * btn : first_kind->parentWidget ()->findChildren<QPushButton *> ())
          if (btn->text () == QStringLiteral ("−")) { btn->click (); break; }
        auto * remaining_bg = editor->findChild<QPushButton *> ("decode_rule_color_1");
        auto * remaining_fg = editor->findChild<QPushButton *> ("decode_rule_foreground_1");
        QVERIFY (remaining_bg && remaining_bg->text ().contains ("Unset"));
        QVERIFY (remaining_fg && remaining_fg->text ().contains ("#00ff88"));

        // Clearing the remaining foreground color keeps OK enabled because the rule still has an alert.
        auto * clear_fg = editor->findChild<QPushButton *> ("decode_rule_foreground_clear_1");
        QVERIFY (clear_fg && clear_fg->isEnabled ());
        clear_fg->click ();
        QVERIFY (ok->isEnabled ());
        editor->accept ();
      });
      QVERIFY (configuration_->edit_decode_rules (nullptr));
    }

    loadConfiguration ();
    auto const * reloaded_policy = configuration_->decode_rule_policy ();
    QVERIFY (reloaded_policy);
    auto const reloaded_effects = editor_rule_effects (evaluate_editor_rules (*reloaded_policy, context));
    QVERIFY (!reloaded_effects.sender_background.isValid ());
    QVERIFY (!reloaded_effects.sender_foreground.isValid ());
    QCOMPARE (reloaded_effects.alert, QStringLiteral ("Wanted"));
  }

  void partialLegacyColorsKeepIndependentAlertControls ()
  {
    using Model = DecodeHighlightingModel;
    auto const& defaults = Model::default_items ();
    Model::HighlightItems const colors {defaults.last (), defaults.first ()};
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (colors));
    settings_->setValue ("Configuration/alert_DXCCOB", true);
    loadConfiguration ();

    auto const name = Model::highlight_name (Model::Highlight::DXCCBand) + " ·";
    for (bool enabled : {false, true})
      {
        visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
          auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
          auto * highlights_view = editor.findChild<QAbstractButton *> ("decode_rule_view_highlights");
          auto * alerts_view = editor.findChild<QAbstractButton *> ("decode_rule_view_alerts");
          auto * up = editor.findChild<QPushButton *> ("decode_rule_move_up");
          auto * down = editor.findChild<QPushButton *> ("decode_rule_move_down");
          QVERIFY (list && highlights_view && alerts_view && up && down);
          QCOMPARE (list->findItems (name, Qt::MatchStartsWith).size (), 1);
          highlights_view->click ();
          QVERIFY (list->findItems (name, Qt::MatchStartsWith).isEmpty ());
          alerts_view->click ();
          auto const rows = list->findItems (name, Qt::MatchStartsWith);
          QCOMPARE (rows.size (), 1);
          list->setCurrentItem (rows.first ());
          QVERIFY (!up->isEnabled () && !down->isEnabled ());
          QVERIFY (!rows.first ()->flags ().testFlag (Qt::ItemIsDragEnabled));
          QVERIFY (!editor.findChild<QCheckBox *> ("decode_rule_builtin_highlight"));
          auto * alert = editor.findChild<QCheckBox *> ("decode_rule_builtin_alert_DXCCOB");
          QVERIFY (alert && alert->isEnabled ());
          QCOMPARE (alert->isChecked (), !enabled);
          alert->click ();
          QCOMPARE (rows.first ()->checkState (), enabled ? Qt::Checked : Qt::Unchecked);
          QVERIFY (editor.builtins ().colors == colors);
        });
        dialog_->accept ();
        QCOMPARE (dialog_->result (), int (QDialog::Accepted));
        loadConfiguration ();
        QCOMPARE (configuration_->builtin_decode_rules ().enabled ("alert_DXCCOB"), enabled);
        QVERIFY (configuration_->builtin_decode_rules ().colors == colors);
      }
  }

  void workedTodayModifierPreservesSuspendedActions ()
  {
    loadConfiguration ();
    auto builtins = configuration_->builtin_decode_rules ();
    builtins.options.insert ("HighlightToday", true);
    builtins.options.insert ("HideToday", false);
    builtins.options.insert ("IgnoreToday", false);
    builtins.options.insert ("TwoDays", false);
    DecodeRulesEditorWidget editor {{}, {}, nullptr, builtins};
    auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
    QVERIFY (list);
    auto const rows = list->findItems ("Worked Today", Qt::MatchStartsWith);
    QCOMPARE (rows.size (), 1);
    auto * today = rows.first ();
    list->setCurrentItem (today);
    QCOMPARE (today->checkState (), Qt::Checked);
    today->setCheckState (Qt::Unchecked);
    QVERIFY (!editor.builtins ().enabled ("HighlightToday"));
    auto * yesterday = editor.findChild<QCheckBox *> ("decode_rule_builtin_TwoDays");
    QVERIFY (yesterday);
    yesterday->click ();
    QCOMPARE (today->checkState (), Qt::Unchecked);
    today->setCheckState (Qt::Checked);
    QVERIFY (editor.builtins ().enabled ("TwoDays"));
    QVERIFY (editor.builtins ().enabled ("HighlightToday"));
    QVERIFY (!editor.builtins ().enabled ("HideToday"));
    QVERIFY (!editor.builtins ().enabled ("IgnoreToday"));
  }

  void directEditorExplainsAudioEvenWithIncompleteRule ()
  {
    for (bool enabled : {false, true})
      {
        DecodeRulesDialog dialog {{}, {}, nullptr, {}, {}, enabled};
        dialog.prepare_direct_apply ();
        dialog.show ();
        auto * status = dialog.findChild<QLabel *> ("decode_rule_audio_status");
        auto * add = dialog.findChild<QPushButton *> ("decode_rule_new");
        auto * apply = dialog.findChild<QPushButton *> ("decode_rule_ok");
        QVERIFY (status && add && apply);
        add->click ();
        QVERIFY (!apply->isEnabled ());
        QVERIFY (status->isVisible ());
        QVERIFY (status->text ().contains (enabled ? "Audio alerts on" : "Audio alerts off"));
        QVERIFY (status->text ().contains ("Settings → Colors & Alerts"));
      }
  }

  void decodeRulesScanningSearchAndOneClickToggling ()
  {
    settings_->setValue ("Configuration/Territory2", "Scotland");
    settings_->setValue ("Common/HideEU", true);
    settings_->setValue ("Common/HideAS", true);
    settings_->setValue ("Configuration/alert_CQ", true);
    loadConfiguration ();

    // Direct apply must keep staged Settings state in sync so a subsequent Settings accept never reverts it.
    {
      QObject lifetime;
      QTimer::singleShot (0, &lifetime, [&] {
        auto * editor = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        QVERIFY (editor);
        auto close = qScopeGuard ([editor] {if (editor->isVisible ()) editor->reject ();});
        auto * list = editor->findChild<QListWidget *> ("decode_rule_list");
        auto * search = editor->findChild<QLineEdit *> ("decode_rule_search");
        auto * all_view = editor->findChild<QAbstractButton *> ("decode_rule_view_all");
        auto * filters_view = editor->findChild<QAbstractButton *> ("decode_rule_view_filters");
        QVERIFY (list && search && all_view && filters_view);
        QVERIFY (filters_view->isChecked ());

        all_view->click ();
        QVERIFY (all_view->isChecked ());
        QStringList expected {"Blacklist", "Whitelist", "Pass", "HighlightBlue", "HighlightOrange", "DXCallGrid",
                              "alert_QSYmessage", "WorkedBefore", "WorkedToday", "Ignored", "KeepCallersVisible",
                              "Territory1", "Territory2", "Territory3", "Territory4", "Continents"};
        for (auto const& color : DecodeHighlightingModel::default_items ())
          expected << QStringLiteral ("color-%1").arg (static_cast<int> (color.type_));
        QStringList visible;
        for (int row = 0; row < list->count (); ++row)
          if (list->item (row)->flags ().testFlag (Qt::ItemIsSelectable))
            visible << list->item (row)->data (Qt::UserRole + 2).toString ();
        expected.sort ();
        visible.sort ();
        QCOMPARE (visible, expected);

        filters_view->click ();
        search->setText ("Keep callers");
        auto const callers = list->findItems ("Keep callers visible", Qt::MatchStartsWith);
        QCOMPARE (callers.size (), 1);
        list->setCurrentItem (callers.first ());
        QCOMPARE (callers.first ()->checkState (), Qt::Unchecked);
        callers.first ()->setCheckState (Qt::Checked);
        auto * keep = editor->findChild<QCheckBox *> ("decode_rule_builtin_KeepCallersVisible");
        QVERIFY (keep && keep->isChecked ());
        QVERIFY (callers.first ()->data (Qt::UserRole + 5).toStringList ().contains ("Filter"));

        // Search finds Continents by individual continent name and Territory by configured country name.
        all_view->click ();
        search->setText ("Europe");
        auto continent_rows = list->findItems ("Continents (EU, AS)", Qt::MatchStartsWith);
        QCOMPARE (continent_rows.size (), 1);
        QCOMPARE (continent_rows.first ()->checkState (), Qt::Checked);

        // 1-click toggling Continents off and back on remembers only the previously selected continents.
        continent_rows.first ()->setCheckState (Qt::Unchecked);
        QCOMPARE (continent_rows.first ()->checkState (), Qt::Unchecked);
        QVERIFY (!continent_rows.first ()->text ().contains ("(EU"));
        continent_rows.first ()->setCheckState (Qt::Checked);
        QCOMPARE (continent_rows.first ()->checkState (), Qt::Checked);
        QVERIFY (continent_rows.first ()->text ().startsWith ("Continents (EU, AS)"));

        search->setText ("Scotland");
        auto territory_rows = list->findItems ("Territory 2 (Scotland)", Qt::MatchStartsWith);
        QCOMPARE (territory_rows.size (), 1);

        // Built-in highlight rule exposes live swatch data and remembers both highlight + alert across 1-click toggle.
        search->clear ();
        auto const cq_name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::CQ);
        auto const cq_rows = list->findItems (cq_name + " ·", Qt::MatchStartsWith);
        QCOMPARE (cq_rows.size (), 1);
        auto * cq = cq_rows.first ();
        list->setCurrentItem (cq);
        QCOMPARE (cq->checkState (), Qt::Checked);
        QVERIFY (cq->data (Qt::UserRole + 6).toBool ());   // RoleHasSwatch
        QVERIFY (cq->data (Qt::UserRole + 7).toBool ());   // RoleSwatchActive
        QVERIFY (cq->data (Qt::UserRole + 8).value<QColor> ().isValid ());
        cq->setCheckState (Qt::Unchecked);
        QVERIFY (!cq->data (Qt::UserRole + 7).toBool ());
        auto * cq_hl = editor->findChild<QCheckBox *> ("decode_rule_builtin_highlight");
        auto * cq_alert = editor->findChild<QCheckBox *> ("decode_rule_builtin_alert_CQ");
        QVERIFY (cq_hl && !cq_hl->isChecked () && cq_alert && !cq_alert->isChecked ());
        cq->setCheckState (Qt::Checked);
        cq_hl = editor->findChild<QCheckBox *> ("decode_rule_builtin_highlight");
        cq_alert = editor->findChild<QCheckBox *> ("decode_rule_builtin_alert_CQ");
        QVERIFY (cq_hl && cq_hl->isChecked () && cq_alert && cq_alert->isChecked ());

        // Filter Scope is folded inline into Blacklist, Whitelist, and Always Pass rather than a separate sidebar row.
        QVERIFY (list->findItems ("Filter Scope", Qt::MatchStartsWith).isEmpty ());
        auto const wl_rows = list->findItems ("Whitelist", Qt::MatchStartsWith);
        QCOMPARE (wl_rows.size (), 1);
        list->setCurrentItem (wl_rows.first ());
        auto * wl_filter = editor->findChild<QCheckBox *> ("decode_rule_builtin_Whitelisted");
        QVERIFY (wl_filter && wl_filter->text () == QStringLiteral ("Filter non-matching decodes"));
        auto * match_in = editor->findChild<QComboBox *> ("decode_rule_builtin_FiltersForWord2");
        auto * auto_only = editor->findChild<QCheckBox *> ("decode_rule_builtin_FiltersForWaitAndPounceOnly");
        QVERIFY (match_in && auto_only && match_in->currentIndex () == 0 && !auto_only->isChecked ());
        match_in->setCurrentIndex (1);
        auto_only->setChecked (true);
        auto const bl_rows = list->findItems ("Blacklist", Qt::MatchStartsWith);
        QCOMPARE (bl_rows.size (), 1);
        list->setCurrentItem (bl_rows.first ());
        auto * bl_filter = editor->findChild<QCheckBox *> ("decode_rule_builtin_Blacklisted");
        QVERIFY (bl_filter && bl_filter->text () == QStringLiteral ("Filter matching decodes"));
        match_in = editor->findChild<QComboBox *> ("decode_rule_builtin_FiltersForWord2");
        auto_only = editor->findChild<QCheckBox *> ("decode_rule_builtin_FiltersForWaitAndPounceOnly");
        QVERIFY (match_in && auto_only && match_in->currentIndex () == 1 && auto_only->isChecked ());
        match_in->setCurrentIndex (0);
        auto_only->setChecked (false);

        // Adding a custom rule clears search, supports pasteable callsign lists, and supports 1-click checkbox toggling.
        search->setText ("nonexistent-rule-query");
        auto * addRule = editor->findChild<QPushButton *> ("decode_rule_new");
        QVERIFY (addRule);
        addRule->click ();
        QVERIFY (search->text ().isEmpty ());
        auto * name = editor->findChild<QLineEdit *> ("decode_rule_name");
        auto * field = editor->findChild<QComboBox *> ("decode_rule_condition_1");
        auto * enabled = editor->findChild<QCheckBox *> ("decode_rule_enabled");
        QVERIFY (name && field && enabled);
        name->selectAll ();
        QTest::keyClicks (name, "Quick toggle rule");
        field->setCurrentIndex (field->findText ("Sender callsign (Exact)"));
        auto * call_list = editor->findChild<QPlainTextEdit *> ("decode_rule_value_1");
        QVERIFY (call_list);
        call_list->setPlainText ("w1aw k1abc\nve2xyz");
        auto * custom_item = list->currentItem ();
        QVERIFY (custom_item && custom_item->checkState () == Qt::Checked);
        QVERIFY (custom_item->data (Qt::UserRole + 6).toBool ());
        custom_item->setCheckState (Qt::Unchecked);
        QVERIFY (!enabled->isChecked ());
        custom_item->setCheckState (Qt::Checked);
        QVERIFY (enabled->isChecked ());

        // Toggle Territory 2 on via 1-click checkbox and apply directly.
        auto const t2_rows = list->findItems ("Territory 2 (Scotland)", Qt::MatchStartsWith);
        QCOMPARE (t2_rows.size (), 1);
        t2_rows.first ()->setCheckState (Qt::Checked);
        editor->accept ();
      });
      QVERIFY (configuration_->edit_decode_rules (nullptr));
    }

    QVERIFY (configuration_->builtin_decode_rules ().enabled ("HideTerritory2"));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("HideEU"));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("HideAS"));
    QVERIFY (!configuration_->builtin_decode_rules ().enabled ("HideNA"));
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("KeepCallersVisible"));
    QVERIFY (configuration_->decode_rule_policy ());
    // Accepting Settings immediately afterward must preserve the directly applied rules.
    ensureAudioChoices ();
    dialog_->accept ();
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("HideTerritory2"));
    QVERIFY (configuration_->decode_rule_policy ());
    loadConfiguration ();
    QVERIFY (configuration_->builtin_decode_rules ().enabled ("KeepCallersVisible"));
  }

  void decodeRulesMigrateAndEditEachProfile ()
  {
    using namespace DecodeRules;
    auto make_rule = [] (QString const& id, QString const& name, PolicyActionKind visibility, QColor const& color) {
      Expression condition;
      condition.kind_ = Expression::Kind::Predicate;
      condition.condition_.field_ = Field::Message;
      condition.condition_.operator_ = Operator::ContainsToken;
      condition.condition_.values_ << "K2ABC";
      PolicyRule rule;
      rule.definition_.id_ = id;
      rule.definition_.name_ = name;
      rule.definition_.mode_ = PatternMode::Structured;
      rule.definition_.expression_ = {Expression::Kind::All, {}, {condition}};
      rule.actions_ = {{"visibility", visibility, ActionScope::Decode, "band-activity", {}},
                       {"color", PolicyActionKind::Background, ActionScope::Decode, "sender", color}};
      return rule;
    };
    QColor const first_color {"#2674af"};
    auto const keep = make_rule ("keep-first", "Keep K2ABC", PolicyActionKind::AllowVisibility, first_color);
    auto const hide = make_rule ("hide-second", "Hide K2ABC", PolicyActionKind::SuppressVisibility, Qt::darkMagenta);
    auto const authored = encode_rule_settings ({keep, hide});

    auto colors = DecodeHighlightingModel::default_items ();
    colors.first ().enabled_ = false;
    colors.first ().foreground_ = QBrush {Qt::white};
    colors.move (0, 2);
    QStringList const home_list {" K9ABC, CQ ", "W1AW"};
    QStringList const edited_list {home_list.first (), "K5ABC", "W1AW", "VE2XYZ"};
    QString const unified_key {"Configuration/UnifiedDecodeRules"};
    settings_->setValue ("MultiSettings/CurrentName", "Home");
    settings_->setValue ("Configuration/Blacklisted", false);
    settings_->setValue ("Configuration/Blacklist1", home_list.first ());
    settings_->setValue ("Configuration/Blacklist12", home_list.last ());
    settings_->setValue ("Configuration/Whitelist1", "K2ABC");
    settings_->setValue ("Common/HighlightWhitelistEntries", true);
    settings_->setValue ("Configuration/Territory2", "Scotland");
    settings_->setValue ("Common/HideTerritory2", true);
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (colors));
    settings_->setValue ("Configuration/DecodeRules", authored);
    settings_->setValue ("MultiSettings/Portable/Configuration/Blacklisted", true);
    settings_->setValue ("MultiSettings/Portable/Configuration/Blacklist1", "DL1ABC");
    settings_->setValue ("MultiSettings/Portable/Configuration/Territory2", "Canada");
    settings_->sync ();
    auto const file = settings_->fileName ();

    auto use_profile = [&] (QString const& name, auto visit) {
      MultiSettings profiles {name, file};
      auto reset = qScopeGuard ([this] {configuration_.reset ();});
      QCOMPARE (profiles.configuration_name (), name);
      loadConfiguration (profiles.settings ());
      visit (*profiles.settings ());
    };
    auto read_blacklist = [this] {
      auto entries = configuration_->builtin_decode_rules ().entries ("Blacklist");
      entries.removeAll (QString {});
      return entries;
    };
    auto check_authored = [&] {
      auto const * policy = configuration_->decode_rule_policy ();
      QVERIFY (policy);
      DecodeContext context;
      context.message_ = "CQ K2ABC FN42";
      auto const plan = evaluate_editor_rules (*policy, context);
      QVERIFY (plan.valid ());
      QCOMPARE (plan.evaluation_.matches_.size (), 2);
      QCOMPARE (plan.evaluation_.matches_.at (0).rule_id_, keep.definition_.id_);
      QCOMPARE (plan.evaluation_.matches_.at (1).rule_id_, hide.definition_.id_);
      auto const effects = editor_rule_effects (plan);
      QVERIFY (!effects.hide);
      QCOMPARE (effects.sender_background, first_color);
    };
    enum class ListEdit { Inspect, Stage };
    auto visit_list = [&] (QStringList const& expected, ListEdit edit = ListEdit::Inspect) {
      visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
        auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
        QVERIFY (list);
        auto const rows = list->findItems ("Blacklist", Qt::MatchStartsWith);
        QCOMPARE (rows.size (), 1);
        list->setCurrentItem (rows.first ());
        auto * entries = editor.findChild<QPlainTextEdit *> ("decode_rule_entries_Blacklist");
        auto * enabled = editor.findChild<QCheckBox *> ("decode_rule_builtin_Blacklisted");
        QVERIFY (entries && entries->isEnabled () && enabled && !enabled->isChecked ());
        auto displayed_entries = entries->toPlainText ().split ('\n');
        displayed_entries.removeAll (QString {});
        QCOMPARE (displayed_entries, expected);
        if (edit == ListEdit::Inspect) return;

        auto const callers = list->findItems ("Keep callers visible", Qt::MatchStartsWith);
        QCOMPARE (callers.size (), 1);
        QCOMPARE (callers.first ()->checkState (), Qt::Unchecked);
        callers.first ()->setCheckState (Qt::Checked);

        dialog_->show ();
        QVERIFY (QTest::qWaitForWindowExposed (dialog_));
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        QApplication::setActiveWindow (dialog_);
#else
        dialog_->activateWindow ();
#endif
        QApplication::processEvents ();
        entries->setFocus (Qt::TabFocusReason);
        QTRY_VERIFY (entries->hasFocus ());
        entries->moveCursor (QTextCursor::End);
        entries->moveCursor (QTextCursor::StartOfLine, QTextCursor::KeepAnchor);
        QTest::keyClicks (entries, "  k5abc, w1aw  ");
        QTest::keyClick (entries, Qt::Key_Return);
        QTest::keyClicks (entries, " ve2xyz  ");
        QTest::keyClick (entries, Qt::Key_Tab);
        QTRY_VERIFY (!entries->hasFocus ());
        QCOMPARE (entries->toPlainText (), edited_list.join ('\n'));
      });
    };

    use_profile ("Home", [&] (QSettings& profile) {
      auto const& builtins = configuration_->builtin_decode_rules ();
      QVERIFY (!builtins.enabled ("Blacklisted"));
      QCOMPARE (builtins.entries ("Blacklist").size (), 12);
      QCOMPARE (read_blacklist (), home_list);
      QVERIFY (!builtins.enabled ("Whitelisted"));
      QVERIFY (builtins.enabled ("HighlightWhitelistEntries"));
      QCOMPARE (builtins.text ("Territory2"), QString {"Scotland"});
      QVERIFY (builtins.enabled ("HideTerritory2"));
      QVERIFY (builtins.colors == colors);
      check_authored ();

      auto * rules_page = dialog_->findChild<QWidget *> ("decode_rules_tab");
      QVERIFY (rules_page);
      auto * alerts = rules_page->findChild<QPushButton *> ("pbAlerts");
      QVERIFY (alerts && alerts->isCheckable ());
      QVERIFY (rules_page->findChild<QComboBox *> ("voices_combo_box"));
      QVERIFY (rules_page->findChild<QPushButton *> ("pb_test_alerts"));
      QVERIFY (!dialog_->findChild<QWidget *> ("alerts_tab"));
      QVERIFY (!dialog_->findChild<QWidget *> ("filters_tab"));
      QVERIFY (!dialog_->findChild<QLineEdit *> ("Blacklist1"));
      QVERIFY (!dialog_->findChild<QLineEdit *> ("Territory2"));

      auto const migrated = profile.value (unified_key).toMap ().value ("options");
      QVERIFY (migrated.isValid ());
      visit_list (home_list, ListEdit::Stage);
      visit_list (edited_list);
      QVERIFY (!configuration_->builtin_decode_rules ().enabled ("KeepCallersVisible"));
      QCOMPARE (read_blacklist (), home_list);
      QCOMPARE (profile.value (unified_key).toMap ().value ("options"), migrated);
      dialog_->reject ();
      visit_list (home_list, ListEdit::Stage);
      ensureAudioChoices ();
      dialog_->accept ();
      QCOMPARE (dialog_->result (), int (QDialog::Accepted));
      QCOMPARE (read_blacklist (), edited_list);
      QCOMPARE (profile.value ("Configuration/Blacklist1").toString (), home_list.first ());
      QCOMPARE (profile.value ("Configuration/Blacklist12").toString (), home_list.last ());
      QCOMPARE (profile.value ("Configuration/DecodeRules").toByteArray (), authored);
    });
    use_profile ("Portable", [&] (QSettings& profile) {
      auto const& builtins = configuration_->builtin_decode_rules ();
      QVERIFY (builtins.enabled ("Blacklisted"));
      QVERIFY (!builtins.enabled ("KeepCallersVisible"));
      QCOMPARE (read_blacklist (), QStringList {"DL1ABC"});
      QCOMPARE (builtins.text ("Territory2"), QString {"Canada"});
      QVERIFY (!builtins.enabled ("HideTerritory2"));
      QVERIFY (!configuration_->decode_rule_policy ());
      QVERIFY (profile.contains (unified_key));
    });
    use_profile ("Home", [&] (QSettings&) {
      QCOMPARE (read_blacklist (), edited_list);
      QVERIFY (!configuration_->builtin_decode_rules ().enabled ("Blacklisted"));
      QVERIFY (configuration_->builtin_decode_rules ().enabled ("KeepCallersVisible"));
      check_authored ();
      visit_list (edited_list);
      visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
        auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
        auto * up = editor.findChild<QPushButton *> ("decode_rule_move_up");
        auto * down = editor.findChild<QPushButton *> ("decode_rule_move_down");
        auto * name = editor.findChild<QLineEdit *> ("decode_rule_name");
        QVERIFY (list && up && down && name);
        auto const count = list->count ();
        auto const keep_rows = list->findItems ("Keep K2ABC", Qt::MatchStartsWith);
        QCOMPARE (keep_rows.size (), 1);
        list->setCurrentItem (keep_rows.first ());
        auto const original_row = list->currentRow ();
        for (auto * move : {down, up, down})
          {
            QVERIFY (move->isEnabled ());
            move->click ();
            QCOMPARE (list->count (), count);
            QCOMPARE (list->currentRow (), original_row + (move == down ? 1 : 0));
            QCOMPARE (list->currentItem ()->data (Qt::UserRole + 2).toString (), keep.definition_.id_);
            QCOMPARE (list->currentItem ()->checkState (), Qt::Checked);
            QCOMPARE (name->text (), keep.definition_.name_);
            auto const rules = editor.effective_rules ();
            QCOMPARE (rules.size (), 2);
            QCOMPARE (rules.first ().definition_.id_, move == down ? hide.definition_.id_ : keep.definition_.id_);
          }

        auto const title = DecodeHighlightingModel::highlight_name (colors.first ().type_) + " ·";
        auto const rows = list->findItems (title, Qt::MatchStartsWith);
        QCOMPARE (rows.size (), 1);
        list->setCurrentItem (rows.first ());
        auto const color_row = list->currentRow ();
        QVERIFY (!up->isEnabled () && down->isEnabled ());
        down->click ();
        QCOMPARE (list->count (), count);
        QCOMPARE (list->currentRow (), color_row + 1);
        QVERIFY (list->currentItem ()->text ().startsWith (title));
        auto expected = colors;
        expected.move (0, 1);
        QVERIFY (editor.builtins ().colors == expected);
        QCOMPARE (editor.effective_rules ().first ().definition_.id_, hide.definition_.id_);
      });
      dialog_->accept ();
      QCOMPARE (dialog_->result (), int (QDialog::Accepted));
    });
    use_profile ("Home", [&] (QSettings&) {
      auto const * policy = configuration_->decode_rule_policy ();
      QVERIFY (policy);
      DecodeContext context;
      context.message_ = "CQ K2ABC FN42";
      auto const plan = evaluate_editor_rules (*policy, context);
      QVERIFY (plan.valid ());
      QCOMPARE (plan.evaluation_.matches_.size (), 2);
      auto const effects = editor_rule_effects (plan);
      QVERIFY (effects.hide);
      QCOMPARE (effects.sender_background, QColor {Qt::darkMagenta});
      auto expected = colors;
      expected.move (0, 1);
      QVERIFY (configuration_->builtin_decode_rules ().colors == expected);
    });
  }

  void interfaceThemeMigratesLegacyPreference_data ()
  {
    QTest::addColumn<QString> ("legacy_value");
    QTest::addColumn<int> ("expected");
    QTest::addColumn<bool> ("expected_legacy_bool");
    QTest::newRow ("dark") << QString {"true"} << 1 << true;
    QTest::newRow ("light") << QString {"false"} << 0 << false;
    QTest::newRow ("follow-system-int") << QString {"2"} << 2 << false;
    QTest::newRow ("night-int") << QString {"4"} << 4 << false;
  }

  void interfaceThemeMigratesLegacyPreference ()
  {
    QFETCH (QString, legacy_value);
    QFETCH (int, expected);
    QFETCH (bool, expected_legacy_bool);
    settings_->setValue ("Common/DarkStyle", legacy_value);
    settings_->sync ();
    loadConfiguration ();
    auto * theme = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    QVERIFY (theme);
    QCOMPARE (theme->currentData ().toInt (), expected);
    QCOMPARE (static_cast<int> (configuration_->interface_theme ()), expected);
    QCOMPARE (settings_->value ("Common/InterfaceTheme").toInt (), expected);
    QCOMPARE (settings_->value ("Common/DarkStyle").toBool (), expected_legacy_bool);
  }

  void interfaceThemePreviewsAndCommitsOnAcceptance_data ()
  {
    QTest::addColumn<bool> ("custom_stylesheet");
    QTest::newRow ("built-in") << false;
    QTest::newRow ("custom-stylesheet") << true;
  }

  void interfaceThemePreviewsAndCommitsOnAcceptance ()
  {
    QFETCH (bool, custom_stylesheet);
    loadConfiguration ();
    using Theme = Configuration::InterfaceTheme;
    auto * theme = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    QVERIFY (theme);
    auto * alerts = dialog_->findChild<QPushButton *> ("pbAlerts");
    auto * test_ptt = dialog_->findChild<QPushButton *> ("test_PTT_push_button");
    QVERIFY (alerts && test_ptt);
    QVERIFY (alerts->styleSheet ().isEmpty ());
    QVERIFY (test_ptt->styleSheet ().isEmpty ());
    auto const accessible_description = theme->accessibleDescription ();
    if (custom_stylesheet)
      configuration_->set_interface_theme_custom_stylesheet_notice ();
    QCOMPARE (theme->toolTip ().isEmpty (), !custom_stylesheet);
    QCOMPARE (theme->accessibleDescription (), custom_stylesheet
              ? accessible_description + ' ' + theme->toolTip () : accessible_description);
    QVERIFY (theme->isEnabled ());
    QList<int> const expected_order {2, 0, 1, 3, 4};
    QList<int> order;
    for (auto index = 0; index < theme->count (); ++index) order.push_back (theme->itemData (index).toInt ());
    QCOMPARE (order, expected_order);
    QCOMPARE (configuration_->interface_theme (), Theme::Light);
    QSignalSpy changes {configuration_.get (), &Configuration::interface_theme_changed};
    theme->setCurrentIndex (theme->findData (1));
    QCOMPARE (changes.count (), 1);
    QCOMPARE (configuration_->interface_theme (), Theme::Dark);
    QVERIFY (!settings_->contains ("Common/InterfaceTheme"));
    dialog_->reject ();
    QCOMPARE (changes.count (), 2);
    QCOMPARE (configuration_->interface_theme (), Theme::Light);
    theme->setCurrentIndex (theme->findData (1));
    dialog_->accept ();
    QCOMPARE (changes.count (), 3);
    QCOMPARE (settings_->value ("Common/InterfaceTheme").toInt (), 1);
    QVERIFY (!settings_->contains ("Common/DarkStyle"));
    loadConfiguration ();
    QCOMPARE (configuration_->interface_theme (), Theme::Dark);
  }

  void followSystemPreferenceSurvivesOpeningAndSavingSettings ()
  {
    settings_->setValue ("Common/InterfaceTheme", 2);
    loadConfiguration ();
    using Theme = Configuration::InterfaceTheme;
    auto * theme = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    QVERIFY (theme);
    QCOMPARE (theme->count (), 5);
    QCOMPARE (theme->currentData ().toInt (), 2);
    QVERIFY (!Configuration::interface_theme_request (configuration_->interface_theme ()));
    QCOMPARE (configuration_->interface_theme (), Theme::FollowSystem);
    dialog_->accept ();
    QCOMPARE (settings_->value ("Common/InterfaceTheme").toInt (), 2);
    QVERIFY (!settings_->value ("Common/DarkStyle").toBool ());
    theme->setCurrentIndex (theme->findData (0));
    dialog_->accept ();
    QCOMPARE (settings_->value ("Common/InterfaceTheme").toInt (), 0);
  }

  void stationFieldsFollowThemeThroughPreviewAndCancel_data ()
  {
    QTest::addColumn<bool> ("configured");
    QTest::newRow ("configured") << true;
    QTest::newRow ("missing call sign") << false;
  }

  void stationFieldsFollowThemeThroughPreviewAndCancel ()
  {
    QFETCH (bool, configured);
    if (configured)
      {
        settings_->setValue ("Configuration/MyCall", "K1ABC");
        settings_->setValue ("Configuration/MyGrid", "FN42");
      }

    auto const font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    Theme theme {*qApp};
    auto const restore_theme = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (original_sheet);
    });
    theme.apply (Theme::Id::Light, font);
    loadConfiguration ();

    auto * selector = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    auto * callsign = dialog_->findChild<QLineEdit *> ("callsign_line_edit");
    auto * grid = dialog_->findChild<QLineEdit *> ("grid_line_edit");
    QVERIFY (selector && callsign && grid);
    QCOMPARE (callsign->text (), configured ? QString {"K1ABC"} : QString {});
    connect (configuration_.get (), &Configuration::interface_theme_changed, &theme, [&] {
      theme.apply (Configuration::interface_theme_request (configuration_->interface_theme ()), font);
      configuration_->refresh_theme_colors ();
    });

    selector->setCurrentIndex (selector->findData (static_cast<int> (Configuration::InterfaceTheme::Dark)));
    QCOMPARE (Theme::activeId (), Theme::Id::Dark);
    for (auto * field : {callsign, grid})
      {
        QCOMPARE (field->palette ().color (QPalette::Active, QPalette::Base),
                  qApp->palette ().color (QPalette::Active, QPalette::Base));
        QCOMPARE (field->palette ().color (QPalette::Active, QPalette::Text),
                  qApp->palette ().color (QPalette::Active, QPalette::Text));
      }

    dialog_->reject ();
    QCOMPARE (Theme::activeId (), Theme::Id::Light);
    for (auto * field : {callsign, grid})
      {
        auto const palette = field->palette ();
        QCOMPARE (palette.color (QPalette::Active, QPalette::Base),
                  configured ? QColor {Qt::white} : QColor {"#ffccff"});
        QVERIFY (Theme::contrastRatio (palette.color (QPalette::Active, QPalette::Base),
                                       palette.color (QPalette::Active, QPalette::Text)) >= 4.5);
      }
  }

  void cloudlogTestResultFollowsThemePreview ()
  {
    auto const font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    Theme theme {*qApp};
    auto const restore = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (original_sheet);
    });
    theme.apply (Theme::Id::Light, font);
    loadConfiguration ();
    auto * selector = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    auto * radio = dialog_->findChild<QCheckBox *> ("cbCloudlogRadio");
    auto * url = dialog_->findChild<QLineEdit *> ("leCloudlogApiUrl");
    auto * key = dialog_->findChild<QLineEdit *> ("leCloudlogApiKey");
    auto * button = dialog_->findChild<QPushButton *> ("pbTestCloudlog");
    QVERIFY (selector && radio && url && key && button);
    connect (configuration_.get (), &Configuration::interface_theme_changed, &theme, [&] {
      theme.apply (Configuration::interface_theme_request (configuration_->interface_theme ()), font);
      configuration_->refresh_theme_colors ();
    });
    auto const select = [&] (Configuration::InterfaceTheme id) {
      selector->setCurrentIndex (selector->findData (static_cast<int> (id)));
    };
    auto const checkDarkResult = [&] (char const * state, Theme::State role) {
      QCOMPARE (button->property ("wsjtxState").toString (), QLatin1String {state});
      auto const colors = Theme::colors (role, Theme::Id::Dark);
      auto const image = button->grab ().toImage ();
      QCOMPARE (button->palette ().color (QPalette::Button), colors.background);
      QCOMPARE (button->palette ().color (QPalette::ButtonText), colors.foreground);
      bool sawFill = false;
      double contrast = 0;
      for (int y = image.height () / 4; y < 3 * image.height () / 4; ++y)
        for (int x = image.width () / 4; x < 3 * image.width () / 4; ++x)
          {
            auto const pixel = image.pixelColor (x, y);
            sawFill |= pixel == colors.background;
            contrast = std::max (contrast, Theme::contrastRatio (colors.background, pixel));
          }
      QVERIFY (sawFill);
      QVERIFY (contrast >= 4.5);
    };

    select (Configuration::InterfaceTheme::Dark);
    radio->setChecked (true);
    QVERIFY (button->isEnabled ());
    url->clear ();
    button->click ();
    checkDarkResult ("error", Theme::State::Error);

    url->setText ("https://cloudlog.test");
    key->setText ("test-key");
    auto const error = button->toolTip ();
    network_.cloudlogAuthReply = R"({"status":"valid","rights":"r"})";
    button->click ();
    QTRY_VERIFY (button->toolTip () != error);
    checkDarkResult ("warning", Theme::State::Warning);
    auto const result = button->toolTip ();
    auto const requests = network_.cloudlogRequests;
    select (Configuration::InterfaceTheme::Light);
    QVERIFY (!button->property ("wsjtxState").isValid ());
    QCOMPARE (button->palette ().color (QPalette::Button), QColor {"orange"});
    select (Configuration::InterfaceTheme::Dark);
    checkDarkResult ("warning", Theme::State::Warning);
    QCOMPARE (button->toolTip (), result);
    QCOMPARE (network_.cloudlogRequests, requests);

    network_.cloudlogAuthReply = R"({"status":"valid","rights":"rw"})";
    button->click ();
    QTRY_VERIFY (button->toolTip () != result);
    checkDarkResult ("active", Theme::State::Active);
    radio->setChecked (false);
    QVERIFY (!button->property ("wsjtxState").isValid ());
    QVERIFY (button->styleSheet ().isEmpty ());
  }

  void decodeHighlightingNoteFollowsThemePreviewAndCancel ()
  {
    auto const font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    Theme theme {*qApp};
    auto const restore_theme = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, font);
      qApp->setStyleSheet (original_sheet);
    });
    theme.apply (Theme::Id::Light, font);
    loadConfiguration ();

    auto * selector = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    QVERIFY (selector);
    auto check_note = [&] (bool visible) {
      visitDecodeRuleEditor ([&] (DecodeRulesEditorWidget& editor) {
        auto * list = editor.findChild<QListWidget *> ("decode_rule_list");
        QVERIFY (list);
        auto const name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::MyCall);
        auto const rows = list->findItems (name, Qt::MatchStartsWith);
        QCOMPARE (rows.size (), 1);
        list->setCurrentItem (rows.first ());
        auto * note = editor.findChild<QLabel *> ("decode_highlighting_theme_note");
        QVERIFY (note);
        QCOMPARE (!note->isHidden (), visible);
        if (Theme::nightRendering ())
          {
            auto * presets = editor.findChild<QMenu *> ("decode_rule_color_presets");
            auto * color = editor.findChild<QPushButton *> ("decode_rule_builtin_background");
            QVERIFY (presets && presets->title () == "Built-in Color Presets"
                     && !presets->menuAction ()->isEnabled () && color && !color->isEnabled ());
            int checked_controls {0};
            for (auto * button : color->parentWidget ()->parentWidget ()->findChildren<QPushButton *> ())
              if (button->text () == "Clear" || button->text ().startsWith ("Reset this highlight"))
                {
                  QVERIFY (!button->isEnabled ());
                  ++checked_controls;
                }
            QCOMPARE (checked_controls, 3);

            // Custom rule color controls must follow the same Night Red disable policy.
            auto * add_rule = editor.findChild<QPushButton *> ("decode_rule_new");
            QVERIFY (add_rule);
            add_rule->click ();
            auto * custom_bg = editor.findChild<QPushButton *> ("decode_rule_color_1");
            auto * custom_fg = editor.findChild<QPushButton *> ("decode_rule_foreground_1");
            auto * custom_bg_clear = editor.findChild<QPushButton *> ("decode_rule_color_clear_1");
            auto * custom_note = editor.findChild<QLabel *> ("decode_rule_custom_theme_note");
            QVERIFY (custom_bg && !custom_bg->isEnabled ());
            QVERIFY (custom_fg && !custom_fg->isEnabled ());
            QVERIFY (custom_bg_clear && !custom_bg_clear->isEnabled ());
            QVERIFY (custom_note && !custom_note->isHidden ());
          }
      });
    };
    check_note (false);
    connect (configuration_.get (), &Configuration::interface_theme_changed, &theme, [&] {
      theme.apply (Configuration::interface_theme_request (configuration_->interface_theme ()), font);
      configuration_->refresh_theme_colors ();
    });

    using InterfaceTheme = Configuration::InterfaceTheme;
    auto const red_green = selector->findData (static_cast<int> (InterfaceTheme::ColorblindSafe));
    auto const dark = selector->findData (static_cast<int> (InterfaceTheme::Dark));
    auto const night = selector->findData (static_cast<int> (InterfaceTheme::NightRed));
    selector->setCurrentIndex (red_green);
    check_note (true);
    selector->setCurrentIndex (dark);
    check_note (false);
    selector->setCurrentIndex (night);
    QVERIFY (Theme::nightRendering ());
    check_note (true);
    selector->setCurrentIndex (red_green);
    check_note (true);
    dialog_->reject ();
    check_note (false);
  }

  void alternateInterfaceThemeRoundTrips_data ()
  {
    QTest::addColumn<int> ("stored");
    QTest::newRow ("colorblind") << 3;
    QTest::newRow ("night") << 4;
  }

  void alternateInterfaceThemeRoundTrips ()
  {
    QFETCH (int, stored);
    loadConfiguration ();
    auto * selector = dialog_->findChild<QComboBox *> ("interface_theme_combo_box");
    QVERIFY (selector);
    selector->setCurrentIndex (selector->findData (stored));
    QCOMPARE (static_cast<int> (configuration_->interface_theme ()), stored);
    dialog_->reject ();
    QCOMPARE (static_cast<int> (configuration_->interface_theme ()), 0);
    QVERIFY (!settings_->contains ("Common/InterfaceTheme"));
    selector->setCurrentIndex (selector->findData (stored));
    dialog_->accept ();
    QCOMPARE (settings_->value ("Common/InterfaceTheme").toInt (), stored);
    QVERIFY (!settings_->value ("Common/DarkStyle").toBool ());
    loadConfiguration ();
    QCOMPARE (static_cast<int> (configuration_->interface_theme ()), stored);
  }

  void bestSpDefaultsAndAcceptCancel ()
  {
    loadConfiguration ();
    QVERIFY (configuration_->best_sp_new_dxcc ());
    QVERIFY (configuration_->best_sp_new_call_on_band ());
    auto dxcc = dialog_->findChild<QCheckBox *> ("best_sp_new_dxcc_check_box");
    auto call = dialog_->findChild<QCheckBox *> ("best_sp_new_call_on_band_check_box");
    QVERIFY (dxcc && call);
    dxcc->setChecked (false);
    call->setChecked (false);
    dialog_->reject ();
    QVERIFY (configuration_->best_sp_new_dxcc ());
    QVERIFY (configuration_->best_sp_new_call_on_band ());
    QVERIFY (dxcc->isChecked () && call->isChecked ());
    dxcc->setChecked (false);
    call->setChecked (false);
    dialog_->accept ();
    QVERIFY (!configuration_->best_sp_new_dxcc ());
    QVERIFY (!configuration_->best_sp_new_call_on_band ());
    QVERIFY (!settings_->value ("Configuration/BestSPNewDXCC").toBool ());
    QVERIFY (!settings_->value ("Configuration/BestSPNewCallOnBand").toBool ());
  }

  void bestSpPartialProfileWithoutHighlightingUsesNewDefaults ()
  {
    settings_->setValue ("Configuration/MyCall", QStringLiteral ("K1ABC"));
    QVERIFY (!settings_->contains ("Configuration/DecodeHighlighting"));
    loadConfiguration ();
    QVERIFY (configuration_->best_sp_new_dxcc ());
    QVERIFY (configuration_->best_sp_new_call_on_band ());
    QVERIFY (settings_->value ("Configuration/BestSPNewDXCC").toBool ());
    QVERIFY (settings_->value ("Configuration/BestSPNewCallOnBand").toBool ());
  }

  void bestSpMigrationIsIndependentOfLaterColors_data ()
  {
    QTest::addColumn<bool> ("dxcc");
    QTest::addColumn<bool> ("call");
    for (bool dxcc : {false, true})
      for (bool call : {false, true})
        QTest::newRow (qPrintable (QString {"%1-%2"}.arg (dxcc).arg (call))) << dxcc << call;
  }

  void bestSpMigrationIsIndependentOfLaterColors ()
  {
    QFETCH (bool, dxcc);
    QFETCH (bool, call);
    auto highlights = DecodeHighlightingModel::default_items ();
    for (auto& item : highlights)
      {
        if (item.type_ == DecodeHighlightingModel::Highlight::DXCC) item.enabled_ = dxcc;
        if (item.type_ == DecodeHighlightingModel::Highlight::CallBand) item.enabled_ = call;
      }
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
    loadConfiguration ();
    QCOMPARE (configuration_->best_sp_new_dxcc (), dxcc);
    QCOMPARE (configuration_->best_sp_new_call_on_band (), call);
    QCOMPARE (settings_->value ("Configuration/BestSPNewDXCC").toBool (), dxcc);
    QCOMPARE (settings_->value ("Configuration/BestSPNewCallOnBand").toBool (), call);
    configuration_.reset ();
    for (auto& item : highlights)
      {
        if (item.type_ == DecodeHighlightingModel::Highlight::DXCC
            || item.type_ == DecodeHighlightingModel::Highlight::CallBand)
          item.enabled_ = !item.enabled_;
      }
    settings_->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
    settings_->setValue ("Configuration/DXCCEntity", false);
    loadConfiguration ();
    QCOMPARE (configuration_->best_sp_new_dxcc (), dxcc);
    QCOMPARE (configuration_->best_sp_new_call_on_band (), call);
  }

  void translatedRegionAcceptancePreservesKeys ()
  {
    class Translator final : public QTranslator
    {
      QString translate (char const * context, char const *, char const *, int) const override
      {
        return QByteArray {context} == "IARURegions" ? QStringLiteral ("Duplicate label") : QString {};
      }
    } translator;
    QCoreApplication::installTranslator (&translator);
    loadConfiguration ();
    auto combo = dialog_->findChild<QComboBox *> ("region_combo_box");
    QVERIFY (combo);
    QCOMPARE (combo->itemText (1), combo->itemText (2));
    auto const r2 = combo->findData (QVariant::fromValue (IARURegions::R2), Qt::EditRole);
    combo->setCurrentIndex (r2);
    dialog_->accept ();
    QCOMPARE (configuration_->region (), IARURegions::R2);
    dialog_->accept ();
    QCOMPARE (configuration_->region (), IARURegions::R2);
    combo->setCurrentIndex (0);
    dialog_->reject ();
    QCOMPARE (configuration_->region (), IARURegions::R2);
    QCOMPARE (combo->currentIndex (), r2);
    QCoreApplication::removeTranslator (&translator);
  }

  void cancelDiscardsPendingPreference ()
  {
    loadConfiguration ();
    configuration_->set_ui_language_preference ("en");
    QSignalSpy changes {configuration_.get (), &Configuration::ui_language_preference_changed};
    language_->setCurrentIndex (0);
    dialog_->reject ();
    QCOMPARE (language_->currentData ().toString (), QString {"en"});
    QCOMPARE (changes.count (), 0);
  }

  void acceptanceEmitsOnlyChangedPreference ()
  {
    loadConfiguration ();
    QSignalSpy changes {configuration_.get (), &Configuration::ui_language_preference_changed};
    language_->setCurrentIndex (language_->findData (QString {"en"}));
    dialog_->accept ();
    QCOMPARE (changes.count (), 1);
    QCOMPARE (changes.at (0).at (0).toString (), QString {"en"});
    dialog_->accept ();
    QCOMPARE (changes.count (), 1);
    language_->setCurrentIndex (0);
    dialog_->reject ();
    QCOMPARE (language_->currentData ().toString (), QString {"en"});
  }

  void failedValidationDoesNotCommitPreference ()
  {
    loadConfiguration ();
    configuration_->set_ui_language_preference ("en");
    QSignalSpy changes {configuration_.get (), &Configuration::ui_language_preference_changed};
    language_->setCurrentIndex (0);
    auto latitude = dialog_->findChild<QLineEdit *> ("latitude_line_edit");
    QVERIFY (latitude);
    latitude->setText ("100");
    QTimer::singleShot (0, [] {
        auto modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        if (modal) modal->accept ();
      });
    dialog_->accept ();
    QCOMPARE (changes.count (), 0);
    dialog_->reject ();
    QCOMPARE (language_->currentData ().toString (), QString {"en"});
  }

  void personalSoundsPreserveSharedClipsAndRejectInvalidWav ()
  {
    QTemporaryDir data;
    QVERIFY (data.isValid ());
    QFile manifest {data.filePath ("voices.dat")};
    QVERIFY (manifest.open (QIODevice::WriteOnly));
    manifest.write ("de|German\n");
    manifest.close ();
    AlertSoundSets original;
    original.load (QDir {data.path ()}, manifest.fileName ());
    int selected = original.selection ({}, 1);
    QCOMPARE (selected, 1);
    auto draft = original;
    auto const key = QStringLiteral ("Message.wav");
    QFile invalid {data.filePath ("bad.wav")};
    QVERIFY (invalid.open (QIODevice::WriteOnly));
    invalid.write ("RIFF");
    invalid.close ();
    QVERIFY (!draft.assign (selected, key, invalid.fileName ()).isEmpty ());
    QCOMPARE (selected, 1);
    QCOMPARE (draft.sets.size (), original.sets.size ());

    QString const source = QFINDTESTDATA ("../../../sounds/Testing123.wav");
    QCOMPARE (draft.assign (selected, key, source), QString {});
    auto const path = draft.file (selected, key);
    auto const duplicate = draft.create ("Other", selected);
    auto const id = draft.sets.at (duplicate).id;
    {
      AlertSoundsDialog editor {draft, duplicate, nullptr};
      auto * table = editor.findChild<QTableWidget *> ("alert_sounds");
      auto * preview = editor.findChild<QPushButton *> ("preview_sound");
      QVERIFY (table && preview);
      table->setCurrentCell (-1, -1);
      QVERIFY (!preview->isEnabled ());
      table->setCurrentCell (table->rowCount () - 1, 0);
      QSignalSpy played {&editor, &AlertSoundsDialog::preview};
      preview->click ();
      QCOMPARE (played.count (), 1);
      QCOMPARE (played.first ().first ().toString (), path);
    }
    QCOMPARE (draft.save (original), QString {});
    original = draft;
    draft.sets.removeAt (selected);
    QCOMPARE (draft.save (original), QString {});
    AlertSoundSets restored;
    restored.load (QDir {data.path ()}, manifest.fileName ());
    auto const removed = original.sets.at (selected).id;
    int const base = original.voice (selected);
    QCOMPARE (base, 1);
    QCOMPARE (restored.selection (removed, base), base);
    QCOMPARE (restored.selection (removed, selected), 0);
    QCOMPARE (restored.selection (removed, -1), 0);
    int const other = restored.selection (id, 0);
    QCOMPARE (restored.voice (other), base);
    QCOMPARE (restored.sets.at (other).name, QString {"Other"});
    QCOMPARE (restored.file (other, key), path);
    QVERIFY (QFileInfo::exists (path));
    draft = restored;
    draft.sets[other].clips.remove (key);
    QCOMPARE (draft.save (restored), QString {});
    QVERIFY (!QFileInfo::exists (path));
    QVERIFY (QFileInfo::exists (source));
  }

  void unreadableSoundSetsPreserveSelectionUntilReplaced ()
  {
    auto const app = QCoreApplication::applicationName ();
    auto const parent = QFileInfo {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)}.absoluteDir ();
    QVERIFY (parent.mkpath ("."));
    QTemporaryDir data {parent.filePath ("test-alerts-XXXXXX")};
    QVERIFY (data.isValid ());
    auto const cleanup = qScopeGuard ([&] {
      configuration_.reset ();
      QCoreApplication::setApplicationName (app);
    });
    QCoreApplication::setApplicationName (QFileInfo {data.path ()}.fileName ());
    QVERIFY (QDir {data.path ()}.mkdir ("alert-sounds"));
    QFile manifest {data.filePath ("alert-sounds/sets.json")};
    QVERIFY (manifest.open (QIODevice::WriteOnly));
    manifest.write ("[broken");
    manifest.close ();
    settings_->setValue ("Configuration/AlertSoundSet", "evening");
    settings_->setValue ("Configuration/Voice", 999);
    loadConfiguration ();
    configuration_.reset ();
    QCOMPARE (settings_->value ("Configuration/AlertSoundSet").toString (), QString {"evening"});
    QCOMPARE (settings_->value ("Configuration/Voice").toInt (), 999);

    loadConfiguration ();
    auto * sets = dialog_->findChild<QComboBox *> ("voices_combo_box");
    QVERIFY (sets);
    int const unavailable = sets->currentIndex ();
    QVERIFY (unavailable > 0);
    QVERIFY (sets->currentText ().contains ("Unavailable"));
    QCOMPARE (sets->currentData (), sets->itemData (0));
    sets->setCurrentIndex (0);
    dialog_->reject ();
    QCOMPARE (sets->currentIndex (), unavailable);
    ensureAudioChoices ();
    auto * alerts = dialog_->findChild<QPushButton *> ("pbAlerts");
    QVERIFY (alerts);
    alerts->setChecked (true);
    dialog_->accept ();
    QVERIFY (configuration_->alert_Enabled ());
    configuration_.reset ();
    QCOMPARE (settings_->value ("Configuration/AlertSoundSet").toString (), QString {"evening"});
    QCOMPARE (settings_->value ("Configuration/Voice").toInt (), 999);
    QVERIFY (manifest.open (QIODevice::ReadOnly));
    QCOMPARE (manifest.readAll (), QByteArray {"[broken"});
    manifest.close ();

    QVERIFY (manifest.open (QIODevice::WriteOnly));
    manifest.write (R"([{"id":"evening","name":"Evening","base":"","clips":{}}])");
    manifest.close ();
    loadConfiguration ();
    QCOMPARE (dialog_->findChild<QComboBox *> ("voices_combo_box")->currentText (), QString {"Evening"});
    configuration_.reset ();

    QVERIFY (manifest.open (QIODevice::WriteOnly));
    manifest.write ("[broken");
    manifest.close ();
    loadConfiguration ();
    sets = dialog_->findChild<QComboBox *> ("voices_combo_box");
    QVERIFY (sets->currentIndex () > 0);
    sets->setCurrentIndex (0);
    dialog_->accept ();
    configuration_.reset ();
    QVERIFY (!settings_->contains ("Configuration/AlertSoundSet"));
    QCOMPARE (settings_->value ("Configuration/Voice").toInt (), 0);
  }

  void alertSoundEditsFollowSettingsAcceptAndReject ()
  {
    auto const app = QCoreApplication::applicationName ();
    auto const parent = QFileInfo {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)}.absoluteDir ();
    QVERIFY (parent.mkpath ("."));
    QTemporaryDir data {parent.filePath ("test-alerts-XXXXXX")};
    QVERIFY (data.isValid ());
    auto const cleanup = qScopeGuard ([&] {
      configuration_.reset ();
      QCoreApplication::setApplicationName (app);
    });
    QCoreApplication::setApplicationName (QFileInfo {data.path ()}.fileName ());
    loadConfiguration ();
    QCOMPARE (configuration_->writeable_data_dir ().canonicalPath (), QDir {data.path ()}.canonicalPath ());
    auto const key = QStringLiteral ("MyCall.wav");
    auto const original = configuration_->alert_sound_file (key);
    auto const wanted = configuration_->alert_sound_file ("Wanted.wav");
    auto const source = directory_.filePath ("My chime.wav");
    QVERIFY (QFile::copy (QFINDTESTDATA ("../../../sounds/Testing123.wav"), source));
    auto * sets = dialog_->findChild<QComboBox *> ("voices_combo_box");
    QVERIFY (sets);
    int const count = sets->count ();
    QString copy;
    auto edit = [&] (bool restore, bool accept) {
      auto * manage = dialog_->findChild<QPushButton *> ("manage_alert_sounds");
      QVERIFY (manage);
      bool visited = false;
      QObject lifetime;
      QTimer::singleShot (0, &lifetime, [&] {
        auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        auto close = qScopeGuard ([modal] { if (modal && modal->isVisible ()) modal->reject (); });
        auto * editor = qobject_cast<AlertSoundsDialog *> (modal);
        QVERIFY (editor);
        auto * table = editor->findChild<QTableWidget *> ("alert_sounds");
        auto * choose = editor->findChild<QPushButton *> ("choose_sound");
        auto * reset = editor->findChild<QPushButton *> ("restore_sound");
        auto * preview = editor->findChild<QPushButton *> ("preview_sound");
        QVERIFY (table && choose && reset && preview);
        QCOMPARE (table->item (table->currentRow (), 0)->data (Qt::UserRole).toString (), key);
        if (restore)
          {
            QVERIFY (reset->isEnabled ());
            reset->click ();
            QVERIFY (!reset->isEnabled ());
            QCOMPARE (editor->library ().file (editor->selection (), key), original);
          }
        else
          {
            QVERIFY (!reset->isEnabled ());
            QTimer::singleShot (0, &lifetime, [&] {
              auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
              auto dismiss = qScopeGuard ([dialog] { if (dialog && dialog->isVisible ()) dialog->reject (); });
              auto * picker = qobject_cast<QFileDialog *> (dialog);
              QVERIFY (picker);
              picker->selectFile (source);
              dialog->accept ();
            });
            choose->click ();
            QCOMPARE (editor->selection (), count);
            QCOMPARE (table->item (0, 1)->text (), QString {"My chime.wav"});
            QVERIFY (reset->isEnabled ());
            QVERIFY (preview->isEnabled ());
            copy = editor->library ().file (editor->selection (), key);
            QVERIFY (copy != source && copy != original && QFileInfo::exists (copy));
            QCOMPARE (editor->library ().file (editor->selection (), "Wanted.wav"), wanted);
          }
        visited = true;
        if (accept) editor->accept ();
      });
      manage->click ();
      QVERIFY (visited);
    };
    edit (false, false);
    QCOMPARE (sets->count (), count);
    QVERIFY (!QFileInfo::exists (copy));
    edit (false, true);
    QCOMPARE (sets->currentIndex (), count);
    QCOMPARE (configuration_->alert_sound_file (key), original);
    dialog_->reject ();
    QCOMPARE (sets->currentIndex (), 0);
    QVERIFY (!QFileInfo::exists (copy));

    ensureAudioChoices ();
    edit (false, true);
    QVERIFY (QFile::remove (source));
    dialog_->accept ();
    QCOMPARE (configuration_->alert_sound_file (key), copy);
    configuration_.reset ();
    loadConfiguration ();
    QCOMPARE (configuration_->alert_sound_file (key), copy);
    QCOMPARE (configuration_->alert_sound_file ("Wanted.wav"), wanted);
    edit (true, true);
    dialog_->reject ();
    QCOMPARE (configuration_->alert_sound_file (key), copy);
    ensureAudioChoices ();
    edit (true, true);
    dialog_->accept ();
    QCOMPARE (configuration_->alert_sound_file (key), original);
    QVERIFY (!QFileInfo::exists (copy));
  }

  void alertOutputDefaultsAndMissingPinnedDevicePreserved ()
  {
    loadConfiguration ();
    QVERIFY (configuration_->alert_audio_output_name ().isEmpty ());
    QVERIFY (configuration_->alert_audio_issue ().isEmpty ());

    auto * alertCombo = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    auto * notice = dialog_->findChild<QLabel *> ("decode_rule_audio_notice");
    auto * testButton = dialog_->findChild<QPushButton *> ("pb_test_alerts");
    auto * conflictWidget = dialog_->findChild<QWidget *> ("alert_audio_conflict_widget");
    QVERIFY (alertCombo && notice && testButton && conflictWidget);
    QVERIFY (!conflictWidget->isVisibleTo (dialog_));
    QVERIFY (alertCombo->currentText ().startsWith ("Follow system default"));
    QVERIFY (notice->isHidden ());

    // Missing pinned device warns, disables Test, stays silent on play, and persists across unrelated accepts.
    configuration_.reset ();
    settings_->setValue ("Configuration/alert_Enabled", true);
    settings_->setValue ("Configuration/AlertSoundOutName", "Missing USB Headset");
    loadConfiguration ();
    alertCombo = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    notice = dialog_->findChild<QLabel *> ("decode_rule_audio_notice");
    testButton = dialog_->findChild<QPushButton *> ("pb_test_alerts");
    QVERIFY (alertCombo && notice && testButton);

    QCOMPARE (configuration_->alert_audio_output_name (), QString {"Missing USB Headset"});
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    QVERIFY (!testButton->isEnabled ());
    QCOMPARE (notice->property ("wsjtxState").toString (), QString {"warning"});
    QVERIFY (!notice->isHidden ());
    QVERIFY (configuration_->alert_audio_issue ().contains ("unavailable"));
    QSignalSpy changes {configuration_.get (), &Configuration::alert_audio_issue_changed};
    QVERIFY (alertCombo->currentText ().contains ("Not found"));

    auto const sound = QFINDTESTDATA ("../../../sounds/Testing123.wav");
    QVERIFY (QFileInfo {sound}.isReadable ());
    QObject owner;
    bool accepted = true;
    playAlertSound (sound, &owner, configuration_->alert_audio_output (),
                    [&] (bool ok) { accepted = ok; });
    QVERIFY (!accepted);
    QVERIFY (!owner.findChild<QSoundEffect *> ());

    dialog_->accept ();
    QCOMPARE (configuration_->alert_audio_output_name (), QString {"Missing USB Headset"});

    QCOMPARE (changes.count (), 0);
    auto * enabled = dialog_->findChild<QPushButton *> ("pbAlerts");
    QVERIFY (enabled);
    enabled->setChecked (false);
    QVERIFY (notice->isHidden ());
    QVERIFY (!configuration_->alert_audio_issue ().isEmpty ());
    dialog_->accept ();
    QCOMPARE (changes.count (), 1);
    QVERIFY (configuration_->alert_audio_issue ().isEmpty ());

    // Returning to the default can be rejected or accepted.
    Q_EMIT alertCombo->about_to_show_popup ();
    QVERIFY (alertCombo->count () >= 2);
    alertCombo->setCurrentIndex (0);
    QVERIFY (alertCombo->currentText ().startsWith ("Follow system default"));
    dialog_->reject ();
    QCOMPARE (configuration_->alert_audio_output_name (), QString {"Missing USB Headset"});
    QVERIFY (!testButton->isEnabled ());

    Q_EMIT alertCombo->about_to_show_popup ();
    alertCombo->setCurrentIndex (0);
    dialog_->accept ();
    QVERIFY (configuration_->alert_audio_output_name ().isEmpty ());
    configuration_.reset ();
    QVERIFY (!settings_->contains ("Configuration/AlertSoundOutName"));
    QVERIFY (!settings_->contains ("Configuration/AlertSoundOutId"));
  }

  void missingAlertOutputWithoutNameShowsItsId ()
  {
    QByteArray const id {"wsjtx-absent-endpoint"};
    settings_->setValue ("Configuration/AlertSoundOutId", id);
    loadConfiguration ();
    auto * output = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    auto * notice = dialog_->findChild<QLabel *> ("decode_rule_audio_notice");
    QVERIFY (output && notice);
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    QVERIFY (output->currentText ().contains (QString::fromUtf8 (id)));
    QVERIFY (notice->isHidden ());
    dialog_->accept ();
    QCOMPARE (settings_->value ("Configuration/AlertSoundOutId").toByteArray (), id);
    QVERIFY (settings_->value ("Configuration/AlertSoundOutName").toString ().isEmpty ());
  }

  void automaticAlertsCheckTheResolvedDefaultAgainstCommittedTx ()
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    auto const output = QMediaDevices::defaultAudioOutput ();
#else
    auto const output = AudioDeviceInfo::defaultOutputDevice ();
#endif
    if (output.isNull ()) QSKIP ("No default audio output.");
    settings_->setValue ("Configuration/alert_Enabled", true);
    loadConfiguration ();
    auto * tx = dialog_->findChild<LazyFillComboBox *> ("sound_output_combo_box");
    QVERIFY (tx);
    Q_EMIT tx->about_to_show_popup ();
    int match = -1;
    for (int i = 0; i < tx->count (); ++i)
      if (txDevice (tx, i) == output) match = i;
    if (match < 0) QSKIP ("Default output unavailable for radio audio.");
    tx->setCurrentIndex (match);
    dialog_->accept ();
    QVERIFY (configuration_->alert_audio_output_name ().isEmpty ());
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    QVERIFY (configuration_->alert_audio_issue ().contains ("Radio TX"));

    Q_EMIT tx->about_to_show_popup ();
    for (int i = 0; i < tx->count (); ++i)
      {
        auto const other = txDevice (tx, i);
        if (other.isNull () || other == output) continue;
        tx->setCurrentIndex (i);
        QVERIFY (configuration_->alert_audio_output ().isNull ());
        dialog_->accept ();
        QCOMPARE (configuration_->alert_audio_output (), output);
        QVERIFY (configuration_->alert_audio_issue ().isEmpty ());
        break;
      }
  }

  void alertOutputCollisionWarnsOnBothTabsAndJumps ()
  {
    loadConfiguration ();
    auto * txCombo = dialog_->findChild<LazyFillComboBox *> ("sound_output_combo_box");
    auto * alertCombo = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    auto * alertsButton = dialog_->findChild<QPushButton *> ("pbAlerts");
    auto * notice = dialog_->findChild<QLabel *> ("decode_rule_audio_notice");
    auto * conflictWidget = dialog_->findChild<QWidget *> ("alert_audio_conflict_widget");
    auto * conflictLabel = dialog_->findChild<QLabel *> ("alert_audio_conflict_label");
    auto * openAlertButton = dialog_->findChild<QPushButton *> ("open_alert_audio_button");
    auto * tabs = dialog_->findChild<QTabWidget *> ("configuration_tabs");
    auto * audioTab = dialog_->findChild<QWidget *> ("audio_tab");
    auto * rulesTab = dialog_->findChild<QWidget *> ("decode_rules_tab");
    QVERIFY (txCombo && alertCombo && alertsButton && notice
             && conflictWidget && conflictLabel && openAlertButton && tabs && audioTab && rulesTab);

    Q_EMIT txCombo->about_to_show_popup ();
    int realTxIndex = -1;
    for (int i = 0; i < txCombo->count (); ++i)
      if (!txDevice (txCombo, i).isNull ())
        {
          realTxIndex = i;
          break;
        }
    if (realTxIndex < 0) QSKIP ("No local audio output devices available on this host.");

    txCombo->setCurrentIndex (realTxIndex);
    auto const tx = txDevice (txCombo, realTxIndex);
    Q_EMIT alertCombo->about_to_show_popup ();
    int const matchingAlertIndex = alertCombo->findText ("(Radio TX)", Qt::MatchContains);
    QVERIFY (matchingAlertIndex > 0);
    alertCombo->setCurrentIndex (matchingAlertIndex);
    alertsButton->setChecked (false);
    QVERIFY (notice->isHidden ());
    QSignalSpy changes {configuration_.get (), &Configuration::alert_audio_issue_changed};
    tabs->setCurrentWidget (audioTab);
    QVERIFY (!conflictWidget->isVisibleTo (dialog_));
    alertsButton->setChecked (true);
    QVERIFY (!notice->isHidden ());
    QVERIFY (notice->text ().contains ("Radio TX"));
    auto const deviceName = alertCombo->currentText ().chopped (QStringLiteral (" (Radio TX)").size ());
    QVERIFY (!deviceName.isEmpty ());
    for (auto * label : {notice, conflictLabel})
      {
        QCOMPARE (label->accessibleDescription (), deviceName);
        QVERIFY (label->text ().contains (deviceName) || label->toolTip ().contains (deviceName.toHtmlEscaped ()));
      }
    QVERIFY (configuration_->alert_audio_issue ().isEmpty ());
    QVERIFY (conflictWidget->isVisibleTo (dialog_));
    QCOMPARE (conflictLabel->property ("wsjtxState").toString (), QString {"warning"});
    openAlertButton->click ();
    QCOMPARE (tabs->currentWidget (), rulesTab);

    auto * test = dialog_->findChild<QPushButton *> ("pb_test_alerts");
    auto * voices = dialog_->findChild<QComboBox *> ("voices_combo_box");
    QVERIFY (test && voices);
    // A broken confirmation guard must never send audio to a real device.
    voices->setItemData (voices->currentIndex (), directory_.path ());
    cancelAlertTest ("Radio TX output you selected in Settings", [&] { test->click (); });

    auto * manage = dialog_->findChild<QPushButton *> ("manage_alert_sounds");
    QVERIFY (manage);
    bool checked = false;
    QTimer::singleShot (0, manage, [&] {
      auto * modal = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([modal] { if (modal && modal->isVisible ()) modal->reject (); });
      auto * editor = qobject_cast<AlertSoundsDialog *> (modal);
      QVERIFY (editor);
      cancelAlertTest ("Radio TX output you selected in Settings", [&] {
        Q_EMIT editor->preview (directory_.filePath ("unused.wav"));
      });
      checked = true;
    });
    manage->click ();
    QVERIFY (checked);

    dialog_->accept ();
    QCOMPARE (changes.count (), 1);
    QVERIFY (configuration_->alert_audio_issue ().contains ("Radio TX"));
    auto const savedName = configuration_->alert_audio_output_name ();
    QVERIFY (!savedName.isEmpty ());
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    configuration_.reset ();
    QCOMPARE (settings_->value ("Configuration/AlertSoundOutName").toString (), savedName);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QCOMPARE (settings_->value ("Configuration/AlertSoundOutId").toByteArray (), tx.id ());
#endif

    loadConfiguration ();
    QCOMPARE (configuration_->alert_audio_output_name (), savedName);
    QVERIFY (configuration_->alert_audio_issue ().contains ("Radio TX"));
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    cancelAlertTest ("matches your Radio TX output.", [&] {
      configuration_->test_alert_sound (directory_.filePath ("unused.wav"), dialog_);
    });

    txCombo = dialog_->findChild<LazyFillComboBox *> ("sound_output_combo_box");
    alertCombo = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    test = dialog_->findChild<QPushButton *> ("pb_test_alerts");
    voices = dialog_->findChild<QComboBox *> ("voices_combo_box");
    notice = dialog_->findChild<QLabel *> ("decode_rule_audio_notice");
    conflictWidget = dialog_->findChild<QWidget *> ("alert_audio_conflict_widget");
    QVERIFY (txCombo && alertCombo && test && voices && notice && conflictWidget);
    voices->setItemData (voices->currentIndex (), directory_.path ());
    Q_EMIT txCombo->about_to_show_popup ();
    for (int i = 0; i < txCombo->count (); ++i)
      {
        auto const other = txDevice (txCombo, i);
        if (other.isNull () || other == tx) continue;
        txCombo->setCurrentIndex (i);
        QVERIFY (conflictWidget->isHidden ());
        cancelAlertTest ("Your new audio settings have not been applied yet.", [&] { test->click (); });
        dialog_->reject ();
        QCOMPARE (txDevice (txCombo, txCombo->currentIndex ()), tx);
        break;
      }

    Q_EMIT alertCombo->about_to_show_popup ();
    QCOMPARE (alertCombo->currentIndex (), alertCombo->findText ("(Radio TX)", Qt::MatchContains));
    QVERIFY (!conflictWidget->isHidden ());
    for (int i = 1; i < alertCombo->count (); ++i)
      {
        if (alertCombo->itemText (i).contains ("(Radio TX)")) continue;
        alertCombo->setCurrentIndex (i);
        QVERIFY (notice->isHidden ());
        QVERIFY (configuration_->alert_audio_output ().isNull ());
        QVERIFY (conflictWidget->isHidden ());
        break;
      }

    // A disconnected Qt 6 pin must also stay silent when the same settings are opened by Qt 5.
    configuration_.reset ();
    QByteArray const absentId {"absent-output-id"};
    settings_->setValue ("Configuration/AlertSoundOutId", absentId);
    loadConfiguration ();
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    alertCombo = dialog_->findChild<LazyFillComboBox *> ("alert_sound_output_combo_box");
    test = dialog_->findChild<QPushButton *> ("pb_test_alerts");
    conflictWidget = dialog_->findChild<QWidget *> ("alert_audio_conflict_widget");
    QVERIFY (alertCombo && test && conflictWidget);
    Q_EMIT alertCombo->about_to_show_popup ();
    Q_EMIT alertCombo->popup_hidden ();
    QVERIFY (alertCombo->currentText ().contains ("Not found"));
    QVERIFY (!test->isEnabled ());
    QVERIFY (conflictWidget->isHidden ());
    dialog_->accept ();
    QVERIFY (configuration_->alert_audio_output ().isNull ());
    QCOMPARE (settings_->value ("Configuration/AlertSoundOutId").toByteArray (), absentId);
  }
};

QTEST_MAIN (TestConfigurationPreferences)
#include "test_configuration_preferences.moc"
