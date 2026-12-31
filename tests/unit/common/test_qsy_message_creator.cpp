#include <QtTest>

#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>

#include "widgets/QSYMessageCreator.h"
#include "widgets/QSYMessageParser.h"

class TestQSYMessageCreator final : public QObject
{
  Q_OBJECT

private slots:
  void region_change_refreshes_70cm_fm_range_and_encoding ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R2;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_70cm = creator.findChild<QRadioButton *> ("radioBut432");
    auto * band_24g = creator.findChild<QRadioButton *> ("radioBut24192");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * fm_spin = creator.findChild<QSpinBox *> ("fmSpinBox");
    auto * khz_spin = creator.findChild<QSpinBox *> ("kHzBox");
    auto * fm_label = creator.findChild<QLabel *> ("label_2_FM");
    auto * msg_label = creator.findChild<QLabel *> ("messageLabel");
    auto * send_btn = creator.findChild<QPushButton *> ("button1");
    QVERIFY (tabs && band_70cm && band_24g && mode_fm && fm_spin && khz_spin && fm_label && msg_label && send_btn);

    tabs->setCurrentIndex (1);
    band_70cm->click ();
    mode_fm->click ();
    fm_spin->setValue (446);
    khz_spin->setValue (0);
    QCOMPARE (fm_spin->minimum (), 440);
    QCOMPARE (fm_spin->maximum (), 449);
    QCOMPARE (fm_spin->value (), 446);
    QCOMPARE (band_24g->text (), QStringLiteral ("24192 MHz"));

    QSignalSpy sent {&creator, &QSYMessageCreator::sendMessage};

    send_btn->click ();
    QCOMPARE (sent.count (), 1);
    QCOMPARE (sent.last ().first ().toString (), QStringLiteral ("K1ABC.D6000"));
    auto decoded = QSYMessageParser::decode (QStringLiteral ("D6000"), IARURegions::R2);
    QCOMPARE (decoded.frequency_mhz, QStringLiteral ("446.000"));

    // Switch Region 2 -> Region 1 without changing bands.
    region = IARURegions::R1;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->minimum (), 430);
    QCOMPARE (fm_spin->maximum (), 439);
    QCOMPARE (fm_spin->value (), 433);
    QCOMPARE (fm_label->text (), QStringLiteral ("Region 1 MHz"));
    QCOMPARE (band_24g->text (), QStringLiteral ("24048 MHz"));
    QCOMPARE (msg_label->text (), QStringLiteral ("K1ABC.D3000"));

    send_btn->click ();
    QCOMPARE (sent.count (), 2);
    auto const msg_r1 = sent.last ().first ().toString ();
    auto const payload_r1 = msg_r1.section ('.', 1);
    auto const decoded_r1 = QSYMessageParser::decode (payload_r1, IARURegions::R1);
    QVERIFY (decoded_r1.isValid ());
    QCOMPARE (decoded_r1.frequency_mhz, QStringLiteral ("433.000"));

    // Switch Region 1 -> Region 3: a valid in-range non-default MHz is preserved.
    fm_spin->setValue (435);
    region = IARURegions::R3;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->minimum (), 430);
    QCOMPARE (fm_spin->maximum (), 439);
    QCOMPARE (fm_spin->value (), 435);
    QCOMPARE (fm_label->text (), QStringLiteral ("Region 3 MHz"));

    // Switch Region 3 -> Region 2: spinbox range moves back to 440..449.
    region = IARURegions::R2;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->minimum (), 440);
    QCOMPARE (fm_spin->maximum (), 449);
    QCOMPARE (fm_spin->value (), 446);
    QCOMPARE (band_24g->text (), QStringLiteral ("24192 MHz"));
    send_btn->click ();
    auto const payload_r2 = sent.last ().first ().toString ().section ('.', 1);
    auto const decoded_r2 = QSYMessageParser::decode (payload_r2, IARURegions::R2);
    QVERIFY (decoded_r2.isValid ());
    QCOMPARE (decoded_r2.frequency_mhz, QStringLiteral ("446.000"));
  }

  void send_without_region_signal_still_refreshes_stale_range ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R2;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_70cm = creator.findChild<QRadioButton *> ("radioBut432");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * fm_spin = creator.findChild<QSpinBox *> ("fmSpinBox");
    auto * khz_spin = creator.findChild<QSpinBox *> ("kHzBox");
    auto * send_btn = creator.findChild<QPushButton *> ("button1");
    QVERIFY (tabs && band_70cm && mode_fm && fm_spin && khz_spin && send_btn);

    tabs->setCurrentIndex (1);
    band_70cm->click ();
    mode_fm->click ();
    fm_spin->setValue (446);
    khz_spin->setValue (0);

    region = IARURegions::R1;
    QSignalSpy sent {&creator, &QSYMessageCreator::sendMessage};
    send_btn->click ();
    QCOMPARE (sent.count (), 1);
    QCOMPARE (fm_spin->minimum (), 430);
    QCOMPARE (fm_spin->maximum (), 439);
    QVERIFY (fm_spin->value () >= 430 && fm_spin->value () <= 439);
    auto const payload = sent.last ().first ().toString ().section ('.', 1);
    auto const decoded = QSYMessageParser::decode (payload, IARURegions::R1);
    QVERIFY (decoded.isValid ());
    QCOMPARE (decoded.frequency_mhz, QStringLiteral ("%1.000").arg (fm_spin->value ()));
  }

  void region_change_updates_2m_and_222_fm_controls ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R2;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_2m = creator.findChild<QRadioButton *> ("radioBut144");
    auto * band_222 = creator.findChild<QRadioButton *> ("radioBut222");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * fm_spin = creator.findChild<QSpinBox *> ("fmSpinBox");
    auto * khz_spin = creator.findChild<QSpinBox *> ("kHzBox");
    auto * fm_label = creator.findChild<QLabel *> ("label_2_FM");
    auto * send_btn = creator.findChild<QPushButton *> ("button1");
    QVERIFY (tabs && band_2m && band_222 && mode_fm && fm_spin && khz_spin && fm_label && send_btn);

    tabs->setCurrentIndex (1);
    band_2m->click ();
    mode_fm->click ();
    fm_spin->setValue (146);
    khz_spin->setValue (520);
    QCOMPARE (fm_spin->maximum (), 147);

    // 2m Region 2 (146 MHz) -> Region 1 (144..145 MHz).
    region = IARURegions::R1;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->minimum (), 144);
    QCOMPARE (fm_spin->maximum (), 145);
    QCOMPARE (fm_spin->value (), 145);
    QSignalSpy sent {&creator, &QSYMessageCreator::sendMessage};
    send_btn->click ();
    auto const decoded_2m = QSYMessageParser::decode (sent.last ().first ().toString ().section ('.', 1), IARURegions::R1);
    QVERIFY (decoded_2m.isValid ());
    QCOMPARE (decoded_2m.frequency_mhz, QStringLiteral ("145.520"));

    // 222 MHz Region 2 (223 MHz) -> Region 1 (FM spinbox and label hidden, mode '0').
    region = IARURegions::R2;
    creator.refresh_for_region ();
    band_222->click ();
    mode_fm->click ();
    fm_spin->setValue (223);
    khz_spin->setValue (500);
    QVERIFY (!fm_spin->isHidden ());
    region = IARURegions::R1;
    creator.refresh_for_region ();
    QVERIFY (fm_spin->isHidden ());
    QVERIFY (fm_label->isHidden ());
    send_btn->click ();
    QCOMPARE (sent.last ().first ().toString (), QStringLiteral ("K1ABC.C0500"));

    // Switching back to Region 2 restores 222 MHz FM controls.
    region = IARURegions::R2;
    creator.refresh_for_region ();
    QVERIFY (!fm_spin->isHidden ());
    QVERIFY (!fm_label->isHidden ());
    QCOMPARE (fm_spin->minimum (), 222);
    QCOMPARE (fm_spin->maximum (), 223);
    QCOMPARE (fm_spin->value (), 223);

    // Switching to ALL (Region 0) hides FM controls, clears the preview, and suppresses empty send.
    auto * msg_label = creator.findChild<QLabel *> ("messageLabel");
    QVERIFY (msg_label);
    auto const sent_before_all = sent.count ();
    region = IARURegions::ALL;
    creator.refresh_for_region ();
    QVERIFY (fm_spin->isHidden ());
    QVERIFY (fm_label->isHidden ());
    QVERIFY (msg_label->text ().isEmpty ());
    send_btn->click ();
    QCOMPARE (sent.count (), sent_before_all);
    region = IARURegions::R2;
    creator.refresh_for_region ();
    QVERIFY (!fm_spin->isHidden ());
    QVERIFY (!fm_label->isHidden ());
    QCOMPARE (msg_label->text (), QStringLiteral ("K1ABC.C3500"));
  }

  void region_change_from_hidden_222_preserves_operator_khz ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R1;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_222 = creator.findChild<QRadioButton *> ("radioBut222");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * fm_spin = creator.findChild<QSpinBox *> ("fmSpinBox");
    auto * khz_spin = creator.findChild<QSpinBox *> ("kHzBox");
    auto * msg_label = creator.findChild<QLabel *> ("messageLabel");
    QVERIFY (tabs && band_222 && mode_fm && fm_spin && khz_spin && msg_label);

    tabs->setCurrentIndex (1);
    band_222->click ();
    mode_fm->click ();
    khz_spin->setValue (375);
    QVERIFY (fm_spin->isHidden ());
    QCOMPARE (msg_label->text (), QStringLiteral ("K1ABC.C0375"));

    region = IARURegions::R2;
    creator.refresh_for_region ();
    QVERIFY (!fm_spin->isHidden ());
    QCOMPARE (fm_spin->minimum (), 222);
    QCOMPARE (fm_spin->maximum (), 223);
    QCOMPARE (fm_spin->value (), 223);
    QCOMPARE (khz_spin->value (), 375);
    QCOMPARE (creator.getkHzVHF (), 375);
    QCOMPARE (msg_label->text (), QStringLiteral ("K1ABC.C3375"));
  }

  void region_all_clears_fm_subbands_and_blocks_empty_send ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R2;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_2m = creator.findChild<QRadioButton *> ("radioBut144");
    auto * band_70cm = creator.findChild<QRadioButton *> ("radioBut432");
    auto * band_23cm = creator.findChild<QRadioButton *> ("radioBut1296");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * msg_label = creator.findChild<QLabel *> ("messageLabel");
    auto * send_btn = creator.findChild<QPushButton *> ("button1");
    QVERIFY (tabs && band_2m && band_70cm && band_23cm && mode_fm && msg_label && send_btn);

    tabs->setCurrentIndex (1);
    mode_fm->click ();
    QSignalSpy sent {&creator, &QSYMessageCreator::sendMessage};

    for (auto * band_btn : {band_2m, band_70cm, band_23cm})
      {
        region = IARURegions::R2;
        creator.refresh_for_region ();
        band_btn->click ();
        QVERIFY (!msg_label->text ().isEmpty ());
        region = IARURegions::ALL;
        creator.refresh_for_region ();
        QVERIFY (msg_label->text ().isEmpty ());
        send_btn->click ();
        QCOMPARE (sent.count (), 0);
      }
  }

  void band_switch_recalls_saved_mhz_and_hidden_selector_does_not_corrupt_map ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto region = IARURegions::R2;
    QSYMessageCreator creator {&settings, [&] { return region; }};
    creator.getDxBase ("K1ABC");

    auto * tabs = creator.findChild<QTabWidget *> ("tabWidget");
    auto * band_2m = creator.findChild<QRadioButton *> ("radioBut144");
    auto * band_222 = creator.findChild<QRadioButton *> ("radioBut222");
    auto * band_70cm = creator.findChild<QRadioButton *> ("radioBut432");
    auto * band_902 = creator.findChild<QRadioButton *> ("radioBut902");
    auto * mode_fm = creator.findChild<QRadioButton *> ("radioButFM");
    auto * fm_spin = creator.findChild<QSpinBox *> ("fmSpinBox");
    auto * khz_spin = creator.findChild<QSpinBox *> ("kHzBox");
    auto * save_btn = creator.findChild<QPushButton *> ("saveMHzButton");
    auto * send_btn = creator.findChild<QPushButton *> ("button1");
    QVERIFY (tabs && band_2m && band_222 && band_70cm && band_902 && mode_fm && fm_spin && khz_spin && save_btn && send_btn);

    tabs->setCurrentIndex (1);
    // 1. Switching away to 902 MHz and back to 70 cm recalls saved 446.125 MHz, not unsaved 447 MHz.
    band_70cm->click ();
    mode_fm->click ();
    fm_spin->setValue (446);
    khz_spin->setValue (125);
    save_btn->click ();
    fm_spin->setValue (447);
    band_902->click ();
    band_70cm->click ();
    QCOMPARE (fm_spin->value (), 446);
    QCOMPARE (khz_spin->value (), 125);

    // 2. Sending/saving on 222 MHz in Region 1 (hidden fmSpinBox holding 145) must not overwrite saved 222 MHz.
    band_222->click ();
    fm_spin->setValue (222);
    khz_spin->setValue (500);
    save_btn->click ();
    band_2m->click ();
    region = IARURegions::R1;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->value (), 145);
    band_222->click ();
    QVERIFY (fm_spin->isHidden ());
    send_btn->click ();
    save_btn->click ();
    region = IARURegions::R2;
    creator.refresh_for_region ();
    QCOMPARE (fm_spin->value (), 222);
  }
};

QTEST_MAIN (TestQSYMessageCreator)

#include "test_qsy_message_creator.moc"
