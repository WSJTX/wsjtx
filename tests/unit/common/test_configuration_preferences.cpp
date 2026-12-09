#include <QtTest>
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QFontDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSerialPortInfo>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTranslator>
#include <algorithm>
#include <memory>

#include "Configuration.hpp"
#include "MetaDataRegistry.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "models/IARURegions.hpp"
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

  void loadConfiguration ()
  {
    auto serial_ports = [] {
      static auto const snapshot = QSerialPortInfo::availablePorts ();
      return snapshot;
    };
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (),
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
    auto button = dialog_->findChild<QPushButton *> ("color_presets_tool_button");
    QVERIFY (button);
    auto menu = button->menu ();
    QVERIFY (menu);
    auto view = dialog_->findChild<QListView *> ("highlighting_list_view");
    QVERIFY (view);
    auto model = view->model ();
    QVERIFY (model);
    auto const my_call = model->index (0, 0);
    QVERIFY (my_call.isValid ());

    auto checked_presets = [menu] {
        menu->popup (QPoint {});
        QStringList checked;
        for (auto action : menu->actions ())
          if (action->isChecked ()) checked.append (action->text ());
        menu->hide ();
        return checked;
      };

    QString const default_preset {"Default 1 colors (original)"};
    QString const red_green {"Red/green color-vision friendly"};
    QCOMPARE (checked_presets (), QStringList {default_preset});
    QAction * red_green_action = nullptr;
    for (auto action : menu->actions ())
      if (action->text () == red_green) red_green_action = action;
    QVERIFY (red_green_action);
    red_green_action->trigger ();
    QCOMPARE (checked_presets (), QStringList {red_green});

    QVERIFY (model->setData (my_call, Qt::Unchecked, Qt::CheckStateRole));
    QCOMPARE (checked_presets (), QStringList {red_green});
    QVERIFY (model->setData (my_call, QBrush {Qt::magenta}, Qt::BackgroundRole));
    QVERIFY (checked_presets ().isEmpty ());

    dialog_->reject ();
    QCOMPARE (checked_presets (), QStringList {default_preset});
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
    QCOMPARE (settings_->value ("Configuration/DecodedTextFont").toString (),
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
    QCOMPARE (settings_->value ("Configuration/Font").toString (), textFont.toString ());
    QCOMPARE (settings_->value ("Configuration/DecodedTextFont").toString (), decodedFont.toString ());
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
    auto * note = dialog_->findChild<QLabel *> ("decode_highlighting_theme_note");
    QVERIFY (selector && note);
    QVERIFY (note->isHidden ());
    connect (configuration_.get (), &Configuration::interface_theme_changed, &theme, [&] {
      theme.apply (Configuration::interface_theme_request (configuration_->interface_theme ()), font);
      configuration_->refresh_theme_colors ();
    });

    using InterfaceTheme = Configuration::InterfaceTheme;
    auto const red_green = selector->findData (static_cast<int> (InterfaceTheme::ColorblindSafe));
    auto const dark = selector->findData (static_cast<int> (InterfaceTheme::Dark));
    selector->setCurrentIndex (red_green);
    QVERIFY (!note->isHidden ());
    selector->setCurrentIndex (dark);
    QVERIFY (note->isHidden ());
    selector->setCurrentIndex (red_green);
    QVERIFY (!note->isHidden ());
    dialog_->reject ();
    QVERIFY (note->isHidden ());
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
};

QTEST_MAIN (TestConfigurationPreferences)
#include "test_configuration_preferences.moc"
