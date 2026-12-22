#include <QtTest>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QLabel>
#include <QPixmap>
#include <QProgressBar>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QStyle>
#include <QStyleHints>
#include <QStyleOptionButton>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QTemporaryFile>
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
#include <QTextCodec>
#endif

#include <algorithm>
#include <cmath>
#include <array>
#include <limits>
#include <utility>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

#include "qt_helpers.hpp"
#include "widgets/Theme.hpp"

#ifdef Q_OS_WIN
#include <QDialog>
#include <QOperatingSystemVersion>
#include <QScreen>
#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#endif

namespace
{
  struct ApplicationAppearance
  {
    Theme::Id id {Theme::activeId ()};
    QFont font {qApp->font ()};
    QPalette palette {qApp->palette ()};
    QString style {qApp->style ()->objectName ()};
    QString sheet {qApp->styleSheet ()};
  };

  class ScopedTestTheme final : public Theme
  {
  public:
    explicit ScopedTestTheme (ApplicationAppearance original = {})
      : Theme {*qApp}, original_ {std::move (original)}
    {
    }

    ~ScopedTestTheme () override
    {
      apply (original_.id, original_.font);
      qApp->setStyleSheet ({});
      if (!original_.style.isEmpty () && qApp->style ()->objectName () != original_.style)
        qApp->setStyle (original_.style);
      qApp->setPalette (original_.palette);
      qApp->setStyleSheet (original_.sheet);
    }

  private:
    ApplicationAppearance original_;
  };
}

class TestQtHelpers
  : public QObject
{
  Q_OBJECT

public:

private:
  Q_SLOT void serial_port_order_data ()
  {
    QTest::addColumn<QStringList> ("expected");
    QTest::newRow ("COM-zero") << QStringList {"COM0", "COM1", "COM2", "COM10"};
    QTest::newRow ("Unix-prefixes") << QStringList {
      "ttyACM0", "ttyACM2", "ttyACM10", "ttyUSB0", "ttyUSB2", "ttyUSB10"};
    QTest::newRow ("macOS-names") << QStringList {
      "cu.Bluetooth-Incoming-Port", "cu.usbserial-2", "cu.usbserial-10"};
    QTest::newRow ("leading-zeroes") << QStringList {
      "COM0", "COM00", "COM0002", "COM02", "COM2", "COM10"};
    QTest::newRow ("large-suffixes") << QStringList {
      "ttyUSB2", "ttyUSB10", "ttyUSB2147483648", "ttyUSB99999999999999999999",
      "ttyUSB100000000000000000000"};
    QTest::newRow ("mixed-names") << QStringList {
      "", "COM", "COM0", "COM2", "COM10", "COM2A", "COM2A2", "COM2A10",
      "COMA", "com0", "ttyUSB", "ttyUSB0"};
  }

  Q_SLOT void serial_port_order ()
  {
    QFETCH (QStringList, expected);
    auto actual = expected;
    std::reverse (actual.begin (), actual.end ());
    std::sort (actual.begin (), actual.end (), serial_port_name_less);
    QCOMPARE (actual, expected);

    // Check every pair so mixed prefixes and numeric ties have a consistent order.
    for (int i = 0; i < expected.size (); ++i)
      for (int j = 0; j < expected.size (); ++j)
        QCOMPARE (serial_port_name_less (expected.at (i), expected.at (j)), i < j);
  }

  Q_SLOT void round_15s_date_time_up ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 500}};
    QCOMPARE (qt_round_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 30)));
  }

  Q_SLOT void truncate_15s_date_time_up ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 500}};
    QCOMPARE (qt_truncate_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void round_15s_date_time_down ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 499}};
    QCOMPARE (qt_round_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void truncate_15s_date_time_down ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 499}};
    QCOMPARE (qt_truncate_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void round_15s_date_time_on ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 15}};
    QCOMPARE (qt_round_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void truncate_15s_date_time_on ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 15}};
    QCOMPARE (qt_truncate_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void round_15s_date_time_under ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 14, 999}};
    QCOMPARE (qt_round_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void truncate_15s_date_time_under ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 14, 999}};
    QCOMPARE (qt_truncate_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15)));
  }

  Q_SLOT void round_15s_date_time_over ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 15, 1}};
    QCOMPARE (qt_round_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void truncate_15s_date_time_over ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 15, 1}};
    QCOMPARE (qt_truncate_date_time_to (dt, 15000), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void round_7p5s_date_time_up ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 26, 250}};
    QCOMPARE (qt_round_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 30)));
  }

  Q_SLOT void truncate_7p5s_date_time_up ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 26, 250}};
    QCOMPARE (qt_truncate_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void round_7p5s_date_time_down ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 26, 249}};
    QCOMPARE (qt_round_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void truncate_7p5s_date_time_down ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 26, 249}};
    QCOMPARE (qt_truncate_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void round_7p5s_date_time_on ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 500}};
    QCOMPARE (qt_round_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void truncate_7p5s_date_time_on ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 500}};
    QCOMPARE (qt_truncate_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void round_7p5s_date_time_under ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 499}};
    QCOMPARE (qt_round_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void truncate_7p5s_date_time_under ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 499}};
    QCOMPARE (qt_truncate_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 15)));
  }

  Q_SLOT void round_7p5s_date_time_over ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 501}};
    QCOMPARE (qt_round_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void truncate_7p5s_date_time_over ()
  {
    QDateTime dt {QDate {2020, 8, 6}, QTime {14, 15, 22, 501}};
    QCOMPARE (qt_truncate_date_time_to (dt, 7500), QDateTime (QDate (2020, 8, 6), QTime (14, 15, 22, 500)));
  }

  Q_SLOT void date_time_alignment_rejects_non_positive_intervals_data ()
  {
    QTest::addColumn<int> ("milliseconds");

    QTest::newRow ("zero") << 0;
    QTest::newRow ("negative") << -1000;
  }

  Q_SLOT void date_time_alignment_rejects_non_positive_intervals ()
  {
    QFETCH (int, milliseconds);
    auto const dt = QDateTime::fromMSecsSinceEpoch (1234, Qt::UTC);

    QVERIFY (!qt_round_date_time_to (dt, milliseconds).isValid ());
    QVERIFY (!qt_truncate_date_time_to (dt, milliseconds).isValid ());
  }

  Q_SLOT void date_time_alignment_rejects_invalid_date_times ()
  {
    QDateTime const invalid;

    QVERIFY (!qt_round_date_time_to (invalid, 1000).isValid ());
    QVERIFY (!qt_truncate_date_time_to (invalid, 1000).isValid ());
  }

  Q_SLOT void date_time_alignment_handles_positive_boundaries ()
  {
    auto const between_intervals = QDateTime::fromMSecsSinceEpoch (1600, Qt::UTC);
    QCOMPARE (qt_round_date_time_to (between_intervals, 1000).toMSecsSinceEpoch (), qint64 {2000});
    QCOMPARE (qt_truncate_date_time_to (between_intervals, 1000).toMSecsSinceEpoch (), qint64 {1000});

    auto const exact_boundary = QDateTime::fromMSecsSinceEpoch (2000, Qt::UTC);
    QCOMPARE (qt_round_date_time_to (exact_boundary, 1000), exact_boundary);
    QCOMPARE (qt_truncate_date_time_to (exact_boundary, 1000), exact_boundary);
  }

  Q_SLOT void date_time_alignment_handles_pre_epoch_boundaries ()
  {
    auto const before_epoch = QDateTime::fromMSecsSinceEpoch (-1, Qt::UTC);
    QCOMPARE (qt_round_date_time_to (before_epoch, 1000).toMSecsSinceEpoch (), qint64 {0});
    QCOMPARE (qt_truncate_date_time_to (before_epoch, 1000).toMSecsSinceEpoch (), qint64 {-1000});

    auto const midpoint = QDateTime::fromMSecsSinceEpoch (-1500, Qt::UTC);
    QCOMPARE (qt_round_date_time_to (midpoint, 1000).toMSecsSinceEpoch (), qint64 {-1000});

    auto const exact_boundary = QDateTime::fromMSecsSinceEpoch (-2000, Qt::UTC);
    QCOMPARE (qt_round_date_time_to (exact_boundary, 1000), exact_boundary);
    QCOMPARE (qt_truncate_date_time_to (exact_boundary, 1000), exact_boundary);
  }

  Q_SLOT void date_time_alignment_rejects_overflow ()
  {
    auto const maximum = QDateTime::fromMSecsSinceEpoch (std::numeric_limits<qint64>::max (), Qt::UTC);
    QVERIFY (maximum.isValid ());
    QVERIFY (!qt_round_date_time_to (maximum, 2).isValid ());
    QCOMPARE (qt_truncate_date_time_to (maximum, 2).toMSecsSinceEpoch (),
              std::numeric_limits<qint64>::max () - 1);

    auto const minimum = QDateTime::fromMSecsSinceEpoch (std::numeric_limits<qint64>::min (), Qt::UTC);
    QVERIFY (minimum.isValid ());
    QVERIFY (!qt_round_date_time_to (minimum, 3).isValid ());
    QVERIFY (!qt_truncate_date_time_to (minimum, 3).isValid ());
  }

  Q_SLOT void next_cyclic_index_advances_through_all_items ()
  {
    QCOMPARE (next_cyclic_index (0, 5), 1);
    QCOMPARE (next_cyclic_index (1, 5), 2);
    QCOMPARE (next_cyclic_index (2, 5), 3);
    QCOMPARE (next_cyclic_index (3, 5), 4);
    QCOMPARE (next_cyclic_index (4, 5), 0);
  }

  Q_SLOT void next_cyclic_index_starts_from_invalid_index ()
  {
    QCOMPARE (next_cyclic_index (-1, 5), 0);
  }

  Q_SLOT void next_cyclic_index_has_no_empty_index ()
  {
    QCOMPARE (next_cyclic_index (0, 0), -1);
  }

  Q_SLOT void next_cyclic_index_wraps_by_count ()
  {
    QCOMPARE (next_cyclic_index (2, 3), 0);
  }

  Q_SLOT void installed_data_directory_resolves_relative_destination ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    auto const application_directory = QDir {temporary.path ()}.absoluteFilePath ("bin");

    auto const result = resolve_installed_data_directory (application_directory, "share/wsjtx", "..");

    QCOMPARE (result.absolutePath (), QDir {temporary.path ()}.absoluteFilePath ("share/wsjtx"));
  }

  Q_SLOT void installed_data_directory_preserves_absolute_destination ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    auto const destination = QDir {temporary.path ()}.absoluteFilePath ("system-share/wsjtx");

    auto const result = resolve_installed_data_directory ("/ignored/bin", destination, "..");

    QCOMPARE (result.absolutePath (), destination);
  }

  Q_SLOT void installed_data_directory_resolves_macos_bundle_destination ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    auto const application_directory = QDir {temporary.path ()}.absoluteFilePath ("WSJT-X.app/Contents/MacOS");

    auto const result = resolve_installed_data_directory (
      application_directory, "WSJT-X.app/Contents/Resources/wsjtx", "../../..");

    QCOMPARE (result.absolutePath (),
              QDir {temporary.path ()}.absoluteFilePath ("WSJT-X.app/Contents/Resources/wsjtx"));
    QVERIFY (!result.absolutePath ().endsWith ("/wsjtx/wsjtx"));
  }

  Q_SLOT void preferred_sounds_directory_uses_canonical_directory ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QVERIFY (root.mkpath ("share/wsjtx/sounds"));
    QVERIFY (root.mkpath ("bin/sounds"));
    QDir canonical {root.absoluteFilePath ("share/wsjtx/sounds")};
    QDir legacy {root.absoluteFilePath ("bin/sounds")};

    QCOMPARE (preferred_sounds_directory (canonical, legacy).absolutePath (), canonical.absolutePath ());
  }

  Q_SLOT void preferred_sounds_directory_falls_back_to_legacy_directory ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QVERIFY (root.mkpath ("bin/sounds"));
    QDir canonical {root.absoluteFilePath ("share/wsjtx/sounds")};
    QDir legacy {root.absoluteFilePath ("bin/sounds")};

    QCOMPARE (preferred_sounds_directory (canonical, legacy).absolutePath (), legacy.absolutePath ());
  }

  Q_SLOT void preferred_sounds_directory_returns_canonical_when_neither_exists ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QDir canonical {root.absoluteFilePath ("share/wsjtx/sounds")};
    QDir legacy {root.absoluteFilePath ("bin/sounds")};

    QCOMPARE (preferred_sounds_directory (canonical, legacy).absolutePath (), canonical.absolutePath ());
  }

  Q_SLOT void voice_manifest_path_prefers_readable_canonical_manifest ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QVERIFY (root.mkpath ("canonical"));
    QVERIFY (root.mkpath ("legacy"));
    QDir canonical {root.absoluteFilePath ("canonical")};
    QDir legacy {root.absoluteFilePath ("legacy")};
    QFile canonical_manifest {canonical.absoluteFilePath ("voices.dat")};
    QVERIFY (canonical_manifest.open (QIODevice::WriteOnly));
    canonical_manifest.close ();
    QFile legacy_manifest {legacy.absoluteFilePath ("voices.dat")};
    QVERIFY (legacy_manifest.open (QIODevice::WriteOnly));
    legacy_manifest.close ();

    QCOMPARE (voice_manifest_path (canonical, legacy), canonical_manifest.fileName ());
  }

  Q_SLOT void voice_manifest_path_falls_back_when_canonical_base_has_no_manifest ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QVERIFY (root.mkpath ("canonical"));
    QVERIFY (root.mkpath ("legacy"));
    QDir canonical {root.absoluteFilePath ("canonical")};
    QDir legacy {root.absoluteFilePath ("legacy")};
    QFile legacy_manifest {legacy.absoluteFilePath ("voices.dat")};
    QVERIFY (legacy_manifest.open (QIODevice::WriteOnly));
    legacy_manifest.close ();

    QCOMPARE (voice_manifest_path (canonical, legacy), legacy_manifest.fileName ());
  }

  Q_SLOT void voice_manifest_path_is_empty_when_no_manifest_is_readable ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};
    QVERIFY (root.mkpath ("canonical"));
    QVERIFY (root.mkpath ("legacy"));

    QVERIFY (voice_manifest_path (QDir {root.absoluteFilePath ("canonical")},
                                  QDir {root.absoluteFilePath ("legacy")}).isEmpty ());
  }

  Q_SLOT void app_sounds_subdirectory_accepts_relative_children ()
  {
    QVERIFY (app_sounds_subdirectory_is_safe (""));
    QVERIFY (app_sounds_subdirectory_is_safe ("/English"));
    QVERIFY (app_sounds_subdirectory_is_safe ("voices/English"));
  }

  Q_SLOT void app_sounds_subdirectory_rejects_traversal ()
  {
    QVERIFY (!app_sounds_subdirectory_is_safe (".."));
    QVERIFY (!app_sounds_subdirectory_is_safe ("../outside"));
    QVERIFY (!app_sounds_subdirectory_is_safe ("voices/../../outside"));
    QVERIFY (!app_sounds_subdirectory_is_safe ("..\\outside"));
  }

  Q_SLOT void sounds_subdirectory_falls_back_for_traversal ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};

    QCOMPARE (sounds_subdirectory (root, "../outside").absolutePath (), root.absolutePath ());
  }

  Q_SLOT void sounds_subdirectory_resolves_valid_child ()
  {
    QTemporaryDir temporary;
    QVERIFY (temporary.isValid ());
    QDir root {temporary.path ()};

    QCOMPARE (sounds_subdirectory (root, "voices/German").absolutePath (),
              root.absoluteFilePath ("voices/German"));
  }

  Q_SLOT void app_voice_entry_parsing_data ()
  {
    QTest::addColumn<QString> ("record");
    QTest::addColumn<bool> ("valid");
    QTest::addColumn<QString> ("subdirectory");
    QTest::addColumn<QString> ("display_name");

    QTest::newRow ("legacy leading slash") << "/German|Deutsch" << true << "German" << "Deutsch";
    QTest::newRow ("nested and trimmed") << " voices/German | Deutsch " << true << "voices/German" << "Deutsch";
    QTest::newRow ("blank") << "" << false << "" << "";
    QTest::newRow ("missing delimiter") << "German" << false << "" << "";
    QTest::newRow ("empty directory") << "|Deutsch" << false << "" << "";
    QTest::newRow ("root directory") << "/|Deutsch" << false << "" << "";
    QTest::newRow ("empty name") << "German|" << false << "" << "";
    QTest::newRow ("extra delimiter") << "German|Deutsch|extra" << false << "" << "";
    QTest::newRow ("parent traversal") << "../outside|Bad" << false << "" << "";
    QTest::newRow ("nested traversal") << "voices/../../outside|Bad" << false << "" << "";
    QTest::newRow ("backslash traversal") << "..\\outside|Bad" << false << "" << "";
  }

  Q_SLOT void app_voice_entry_parsing ()
  {
    QFETCH (QString, record);
    QFETCH (bool, valid);
    QFETCH (QString, subdirectory);
    QFETCH (QString, display_name);

    QString parsed_subdirectory;
    QString parsed_display_name;
    QCOMPARE (::parse_app_voice_entry (record, parsed_subdirectory, parsed_display_name), valid);
    if (valid)
      {
        QCOMPARE (parsed_subdirectory, subdirectory);
        QCOMPARE (parsed_display_name, display_name);
      }
  }

  Q_SLOT void empty_qso_text_is_a_successful_read ()
  {
    QTemporaryFile file;
    QVERIFY (file.open ());
    QCOMPARE (read_qso_text (file), std::optional<QString> {QString {}});
  }

#ifdef Q_OS_UNIX
  Q_SLOT void qso_text_rejects_partial_reads ()
  {
    int ends[2];
    QVERIFY (::pipe (ends) == 0);
    auto cleanup = qScopeGuard ([&] { ::close (ends[0]); ::close (ends[1]); });
    // Keeping the writer open makes the next read fail with EAGAIN instead of reaching EOF.
    QVERIFY (::fcntl (ends[0], F_SETFL, O_NONBLOCK) != -1);
    QCOMPARE (::write (ends[1], "W1AW", 4), ssize_t {4});
    QFile file;
    QVERIFY (file.open (ends[0], QIODevice::ReadOnly | QIODevice::Text));
    QCOMPARE (file.peek (4), QByteArray {"W1AW"});
    QVERIFY (!read_qso_text (file));
    QCOMPARE (file.error (), QFileDevice::ReadError);
  }
#endif

  Q_SLOT void mixed_qso_text_preserves_utf8_and_legacy_lines ()
  {
    QTemporaryFile file;
    QVERIFY (file.open ());
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    auto previous = QTextCodec::codecForLocale ();
    auto restore = qScopeGuard ([previous] { QTextCodec::setCodecForLocale (previous); });
    auto windows = QTextCodec::codecForName ("Windows-1252");
    QVERIFY (windows);
    QTextCodec::setCodecForLocale (windows);
#endif
    QByteArray const legacy {"Caf\xe9"};
    auto const unicode = QString::fromUtf8 ("Caf\xc3\xa9 / \xe6\x9d\xb1\xe4\xba\xac");
    auto const data = "\xef\xbb\xbf\n" + legacy;
    QCOMPARE (file.write (data), qint64 (data.size ()));
    QVERIFY (file.seek (0));
    auto const old_comment = QString::fromLocal8Bit (legacy);
    QCOMPARE (read_qso_text (file), std::optional<QString> {"\n" + old_comment});
    file.close ();
    QVERIFY (append_qso_comment (file.fileName (), unicode));
    QVERIFY (append_qso_comment (file.fileName (), QString {QChar::ReplacementCharacter}));
    QFile updated {file.fileName ()};
    QVERIFY (updated.open (QIODevice::ReadOnly | QIODevice::Text));
    QCOMPARE (updated.readAll (), data + "\n" + unicode.toUtf8 () + "\n\xef\xbf\xbd\n");
    QVERIFY (updated.seek (0));
    QCOMPARE (read_qso_text (updated), std::optional<QString> {"\n" + old_comment + "\n" + unicode + "\n"
              + QChar {QChar::ReplacementCharacter} + "\n"});
  }

  Q_SLOT void appending_preserves_utf16_comments ()
  {
    QTemporaryFile file;
    QVERIFY (file.open ());
    auto const bytes = QByteArray::fromHex ("fffe4100e900");
    QCOMPARE (file.write (bytes), qint64 (bytes.size ()));
    file.close ();
    QVERIFY (append_qso_comment (file.fileName (), "B"));
    QFile updated {file.fileName ()};
    QVERIFY (updated.open (QIODevice::ReadOnly | QIODevice::Text));
    QCOMPARE (read_qso_text (updated), std::optional<QString> {QString::fromUtf8 ("A\xc3\xa9\nB\n")});
  }

  Q_SLOT void writable_file_path_uses_writable_dir ()
  {
    QTemporaryDir writable;
    QVERIFY (writable.isValid ());

    QCOMPARE (writable_file_path (QDir {writable.path ()}, "wsjtx.log"),
              QDir {writable.path ()}.absoluteFilePath ("wsjtx.log"));
  }

  Q_SLOT void writable_override_or_installed_file_path_uses_installed_default ()
  {
    QTemporaryDir writable;
    QTemporaryDir installed;
    QVERIFY (writable.isValid ());
    QVERIFY (installed.isValid ());
    QFile file {QDir {installed.path ()}.absoluteFilePath ("cty.dat")};
    QVERIFY (file.open (QIODevice::WriteOnly));
    file.close ();

    QCOMPARE (writable_override_or_installed_file_path (QDir {writable.path ()}, QDir {installed.path ()}, "cty.dat"),
              QDir {installed.path ()}.absoluteFilePath ("cty.dat"));
  }

  Q_SLOT void writable_override_or_installed_file_path_uses_installed_default_when_missing ()
  {
    QTemporaryDir writable;
    QTemporaryDir installed;
    QVERIFY (writable.isValid ());
    QVERIFY (installed.isValid ());

    QCOMPARE (writable_override_or_installed_file_path (QDir {writable.path ()}, QDir {installed.path ()}, "cty.dat"),
              QDir {installed.path ()}.absoluteFilePath ("cty.dat"));
  }

  Q_SLOT void writable_override_or_installed_file_path_prefers_writable_override ()
  {
    QTemporaryDir writable;
    QTemporaryDir installed;
    QVERIFY (writable.isValid ());
    QVERIFY (installed.isValid ());
    QFile installed_file {QDir {installed.path ()}.absoluteFilePath ("cty.dat")};
    QVERIFY (installed_file.open (QIODevice::WriteOnly));
    installed_file.close ();
    QFile writable_file {QDir {writable.path ()}.absoluteFilePath ("cty.dat")};
    QVERIFY (writable_file.open (QIODevice::WriteOnly));
    writable_file.close ();

    QCOMPARE (writable_override_or_installed_file_path (QDir {writable.path ()}, QDir {installed.path ()}, "cty.dat"),
              QDir {writable.path ()}.absoluteFilePath ("cty.dat"));
  }

  Q_SLOT void ensure_parent_directory_creates_append_parent ()
  {
    QTemporaryDir writable;
    QVERIFY (writable.isValid ());
    auto const& file_path = QDir {writable.path ()}.absoluteFilePath ("nested/wsjtx_log.adi");

    QVERIFY (ensure_parent_directory (file_path));
    QVERIFY (QDir {writable.path ()}.exists ("nested"));
  }

  Q_SLOT void is_multicast_address_data ()
  {
    QTest::addColumn<QString> ("addr");
    QTest::addColumn<bool> ("result");

    QTest::newRow ("loopback") << "127.0.0.1" << false;
    QTest::newRow ("looback IPv6") << "::1" << false;
    QTest::newRow ("lowest-") << "223.255.255.255" << false;
    QTest::newRow ("lowest") << "224.0.0.0" << true;
    QTest::newRow ("lowest- IPv6") << "feff:ffff:ffff:ffff:ffff:ffff:ffff:ffff" << false;
    QTest::newRow ("lowest IPv6") << "ff00::" << true;
    QTest::newRow ("highest") << "239.255.255.255" << true;
    QTest::newRow ("highest+") << "240.0.0.0" << false;
    QTest::newRow ("highest IPv6") << "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff" << true;
  }

  Q_SLOT void is_multicast_address ()
  {
    QFETCH (QString, addr);
    QFETCH (bool, result);

    QCOMPARE (::is_multicast_address (QHostAddress {addr}), result);
  }

  Q_SLOT void is_MAC_ambiguous_multicast_address_data ()
  {
    QTest::addColumn<QString> ("addr");
    QTest::addColumn<bool> ("result");

    QTest::newRow ("loopback") << "127.0.0.1" << false;
    QTest::newRow ("looback IPv6") << "::1" << false;

    QTest::newRow ("lowest- R1") << "223.255.255.255" << false;
    QTest::newRow ("lowest R1") << "224.0.0.0" << false;
    QTest::newRow ("highest R1") << "224.0.0.255" << false;
    QTest::newRow ("highest+ R1") << "224.0.1.0" << false;
    QTest::newRow ("lowest- R1A") << "224.127.255.255" << false;
    QTest::newRow ("lowest R1A") << "224.128.0.0" << true;
    QTest::newRow ("highest R1A") << "224.128.0.255" << true;
    QTest::newRow ("highest+ R1A") << "224.128.1.0" << false;

    QTest::newRow ("lowest- R2") << "224.255.255.255" << false;
    QTest::newRow ("lowest R2") << "225.0.0.0" << true;
    QTest::newRow ("highest R2") << "225.0.0.255" << true;
    QTest::newRow ("highest+ R2") << "225.0.1.0" << false;
    QTest::newRow ("lowest- R2A") << "225.127.255.255" << false;
    QTest::newRow ("lowest R2A") << "225.128.0.0" << true;
    QTest::newRow ("highest R2A") << "225.128.0.255" << true;
    QTest::newRow ("highest+ R2A") << "225.128.1.0" << false;

    QTest::newRow ("lowest- R3") << "238.255.255.255" << false;
    QTest::newRow ("lowest R3") << "239.0.0.0" << true;
    QTest::newRow ("highest R3") << "239.0.0.255" << true;
    QTest::newRow ("highest+ R3") << "239.0.1.0" << false;
    QTest::newRow ("lowest- R3A") << "239.127.255.255" << false;
    QTest::newRow ("lowest R3A") << "239.128.0.0" << true;
    QTest::newRow ("highest R3A") << "239.128.0.255" << true;
    QTest::newRow ("highest+ R3A") << "239.128.1.0" << false;

    QTest::newRow ("lowest- IPv6") << "feff:ffff:ffff:ffff:ffff:ffff:ffff:ffff" << false;
    QTest::newRow ("lowest IPv6") << "ff00::" << false;
    QTest::newRow ("highest") << "239.255.255.255" << false;
    QTest::newRow ("highest+") << "240.0.0.0" << false;
    QTest::newRow ("highest IPv6") << "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff" << false;
  }

  Q_SLOT void is_MAC_ambiguous_multicast_address ()
  {
    QFETCH (QString, addr);
    QFETCH (bool, result);

    QCOMPARE (::is_MAC_ambiguous_multicast_address (QHostAddress {addr}), result);
  }

  Q_SLOT void theme_preserves_font_hierarchy_data ()
  {
    QTest::addColumn<bool> ("dark");
    QTest::newRow ("light") << false;
    QTest::newRow ("dark") << true;
  }

  Q_SLOT void theme_preserves_font_hierarchy ()
  {
    QFETCH (bool, dark);
    ScopedTestTheme theme;
    theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, QFont {"Arial", 10});
    QWidget window;
    QLabel ordinary {&window};
    QLabel dial {&window};
    QLabel utc {&window};
    dial.setObjectName ("labDialFreq");
    utc.setObjectName ("labUTC");
    QPushButton button {&window};
    QComboBox combo {&window};
    QLineEdit editor {&window};
    QWidget * const ordinary_controls[] {&ordinary, &button, &combo, &editor};
    for (int size : {10, 15})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, QFont {"Arial", size});
        for (auto * widget : ordinary_controls)
          {
            widget->ensurePolished ();
            QCOMPARE (widget->font ().pointSize (), size);
          }
        for (auto * readout : {&dial, &utc})
          {
            readout->ensurePolished ();
            QCOMPARE (readout->font ().pointSize (), size * 8 / 5);
          }
      }
#ifdef Q_OS_MACOS
    QCOMPARE (qApp->styleSheet ().contains ("QPushButton[wsjtxCompact"), !dark);
#endif
  }

  Q_SLOT void theme_restores_startup_palette_and_style_data ()
  {
    QTest::addColumn<bool> ("dark_startup");
    QTest::newRow ("light-startup-palette") << false;
    QTest::newRow ("dark-startup-palette") << true;
  }

  Q_SLOT void theme_restores_startup_palette_and_style ()
  {
    QFETCH (bool, dark_startup);
    ApplicationAppearance const original;
    auto startup_palette = original.palette;
    startup_palette.setColor (QPalette::Window, dark_startup ? Qt::black : Qt::white);
    startup_palette.setColor (QPalette::WindowText, dark_startup ? Qt::white : Qt::black);
    qApp->setPalette (startup_palette);
    auto const expected_startup_palette = qApp->palette ();
    ScopedTestTheme theme {original};
    theme.apply (Theme::Id::Light, original.font);
    auto const light_style = dark_startup ? QStringLiteral ("fusion") : original.style;
    auto const light_palette = dark_startup ? QPalette {QColor {"#efefef"}} : expected_startup_palette;
    QCOMPARE (qApp->palette (), light_palette);
    theme.apply (Theme::Id::Dark, original.font);
    QWidget window;
    window.ensurePolished ();
    QCOMPARE (qApp->palette ().color (QPalette::Window), QColor {"#202020"});
    QCOMPARE (window.palette ().color (QPalette::Window), QColor {"#202020"});
    theme.apply (Theme::Id::Light, original.font);
    qApp->setStyleSheet ({});
    QCOMPARE (qApp->style ()->objectName (), light_style);
    QCOMPARE (qApp->palette (), light_palette);
    QCOMPARE (window.palette ().color (QPalette::Window), light_palette.color (QPalette::Window));
  }

  Q_SLOT void theme_repolishes_state_changes ()
  {
    ScopedTestTheme theme;
    QVERIFY (!theme.hasExternalStyleSheet ());
    theme.apply (Theme::Id::Light, qApp->font ());
    QPushButton button;
    button.ensurePolished ();
    auto const ordinary = button.palette ().color (QPalette::ButtonText);
    Theme::setState (&button, Theme::State::Warning);
    QCOMPARE (button.palette ().color (QPalette::ButtonText), Theme::colors (Theme::State::Warning, Theme::Id::Light).foreground);
    Theme::setState (&button, Theme::State::Transmit);
    QCOMPARE (button.palette ().color (QPalette::ButtonText), Theme::colors (Theme::State::Transmit, Theme::Id::Light).foreground);
    Theme::setState (&button, Theme::State::Normal);
    QCOMPARE (button.palette ().color (QPalette::ButtonText), ordinary);
    QVERIFY (button.styleSheet ().isEmpty ());
  }

  Q_SLOT void custom_stylesheet_keeps_operating_colors_data ()
  {
    QTest::addColumn<QString> ("sheet");
    QTest::newRow ("unrelated-rule") << QStringLiteral ("QLabel#other { color: blue; }");
    QTest::newRow ("bundled-dark") << QStringLiteral ("file:///:/qdarkstyle/style.qss");
  }

  Q_SLOT void custom_stylesheet_keeps_operating_colors ()
  {
    QFETCH (QString, sheet);
    ApplicationAppearance const original;
    qApp->setStyleSheet (sheet);
    ScopedTestTheme theme {original};
    QVERIFY (theme.hasExternalStyleSheet ());
    using State = Theme::State;
    for (auto id : {Theme::Id::Light, Theme::Id::Dark, Theme::Id::ColorblindSafe, Theme::Id::NightRed})
      {
        theme.apply (id, original.font);
        if (sheet.endsWith ("style.qss"))
          {
            QPushButton ordinary;
            QCOMPARE (ordinary.grab ().toImage ().pixelColor (10, 10), QColor {"#505f69"});
          }
        for (QString name : {"monitorButton", "autoButton", "tuneButton"})
          {
            QPushButton button;
            button.setObjectName (name);
            button.setCheckable (true);
            button.setChecked (true);
            auto const state = name == "monitorButton" ? State::Active : State::Transmit;
            if (name != "tuneButton") Theme::setState (&button, state);
            button.resize (120, 40);
            QCOMPARE (button.grab ().toImage ().pixelColor (10, 10), Theme::colors (state, id).background);
          }
      }
  }

  Q_SLOT void custom_stylesheet_overrides_state_rules_and_resolves_relative_assets ()
  {
    QTemporaryDir files;
    QVERIFY (files.isValid ());
    QColor const marker_color {199, 37, 81};
    QPixmap marker {4, 4};
    marker.fill (marker_color);
    QVERIFY (marker.save (files.filePath ("marker (1).png")));
    QFile file {files.filePath ("custom.qss")};
    QVERIFY (file.open (QIODevice::WriteOnly));
    file.write ("QPushButton[wsjtxState=warning] { color: #4321ab; border: 0; "
                "background-color: black; background-image: url(\"marker (1).png\"); }"
                "QLabel[wsjtxState=ft8] { color: #4321ab; background-color: #171819; }"
                "QLabel[wsjtxState=jttyDiddle] { color: #263748; }"
                "QSpinBox[wsjtxState=noTxPercentage]:enabled { color: #374859; }");
    file.close ();

    ApplicationAppearance const original;
    auto const original_directory = QDir::currentPath ();
    auto const restore_directory = qScopeGuard ([&] { QDir::setCurrent (original_directory); });
    QVERIFY (QDir::setCurrent (files.path ()));
    auto const prefix = QStringLiteral ("file:///");
    qApp->setStyleSheet (prefix + QStringLiteral ("custom.qss"));
    ScopedTestTheme theme {original};
    QVERIFY (theme.hasExternalStyleSheet ());
    QVERIFY (QDir::setCurrent (original_directory));

    auto const font = qApp->font ();
    for (bool dark : {false, true, false})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        QPushButton monitor;
        monitor.setObjectName ("monitorButton");
        Theme::setState (&monitor, Theme::State::Active);
        QCOMPARE (monitor.grab ().toImage ().pixelColor (10, 10), Theme::colors (Theme::State::Active).background);
        QPushButton button;
        Theme::setState (&button, Theme::State::Warning);
        button.resize (80, 30);
        QCOMPARE (button.palette ().color (QPalette::ButtonText), QColor {"#4321ab"});
        QCOMPARE (button.grab ().toImage ().pixelColor (10, 10), marker_color);
        QLabel badge;
        badge.resize (80, 24);
        Theme::setMode (&badge, QStringLiteral ("FT8"));
        set_widget_font_style (&badge, QFont {"Arial", 15});
        QCOMPARE (badge.grab ().toImage ().pixelColor (10, 10), QColor {"#171819"});
        QCOMPARE (badge.font ().pointSize (), 15);
        QCOMPARE (badge.palette ().color (QPalette::WindowText), QColor {"#4321ab"});
        Theme::setMode (&badge, QStringLiteral ("Q65"));
        QVERIFY (badge.grab ().toImage ().pixelColor (10, 10) != QColor {"#171819"});
        QLabel pill;
        pill.setObjectName ("labelJttyPttState");
        Theme::setState (&pill, Theme::State::Waiting);
        QCOMPARE (pill.palette ().color (QPalette::WindowText), QColor {"#263748"});
        QSpinBox percentage;
        percentage.setObjectName ("sbTxPercent");
        Theme::setState (&percentage, Theme::State::Warning);
        QCOMPARE (percentage.palette ().color (QPalette::Text), QColor {"#374859"});
      }
  }

  Q_SLOT void mode_badges_use_mode_names_and_theme_colors ()
  {
    ScopedTestTheme theme;
    theme.apply (Theme::Id::Light, qApp->font ());
    QLabel badge;
    badge.resize (80, 24);
    struct ModeBadge {char const * mode; char const * state; char const * fill;};
    ModeBadge const badges[] {
      {"Echo", "echo", "#66ffff"}, {"FreqCal", "freqCal", "#ff9933"},
      {"FST4", "fst4", "#99ff66"}, {"FST4W", "fst4w", "#6699ff"},
      {"FT4", "ft4", "#ff0099"}, {"FT8", "ft8", "#ff6699"},
      {"JT4", "jt4", "#cc99ff"}, {"JT9", "jt9", "#ff6ec7"},
      {"JT65", "jt65", "#66ff66"}, {"JTTY", "jtty", "#9999ff"},
      {"MSK144", "msk144", "#ff6666"}, {"Q65", "q65", "#99ff33"},
      {"WSPR", "wspr", "#ff66ff"},
    };
    for (auto const& mode : badges)
      {
        Theme::setMode (&badge, QLatin1String {mode.mode});
        QCOMPARE (badge.property ("wsjtxState").toString (), QLatin1String {mode.state});
        QCOMPARE (badge.grab ().toImage ().pixelColor (10, 10), QColor {QLatin1String {mode.fill}});
      }
    theme.apply (Theme::Id::Dark, qApp->font ());
    for (auto const& mode : badges)
      {
        Theme::setMode (&badge, QLatin1String {mode.mode});
        QCOMPARE (badge.property ("wsjtxState").toString (), QLatin1String {mode.state});
        auto const fill = badge.grab ().toImage ().pixelColor (10, 10);
        auto const text = badge.palette ().color (QPalette::WindowText);
        QColor const light_fill {QLatin1String {mode.fill}};
        QVERIFY2 (fill != qApp->palette ().color (QPalette::Window), mode.mode);
        QVERIFY2 (Theme::contrastRatio (fill, text) >= 4.5, mode.mode);
        QVERIFY2 (Theme::contrastRatio (fill, Qt::black) < Theme::contrastRatio (light_fill, Qt::black), mode.mode);
      }
    Theme::setMode (&badge, {});
    QVERIFY (!badge.property ("wsjtxState").isValid ());
  }

  Q_SLOT void operating_controls_keep_light_fills_and_use_darker_fills_in_dark_mode ()
  {
    ScopedTestTheme theme;
    theme.apply (Theme::Id::Light, qApp->font ());
    QPushButton button;
    button.resize (80, 30);
    using State = Theme::State;
    std::pair<State, QColor> const light_colors[] {
      {State::Active, Qt::green}, {State::Warning, Qt::yellow}, {State::Waiting, QColor {"#ff7a05"}},
    };
    for (auto const& [state, light_fill] : light_colors)
      {
        Theme::setState (&button, state);
        QCOMPARE (button.grab ().toImage ().pixelColor (10, 10), light_fill);
      }
    QPushButton rig_status;
    rig_status.setObjectName ("readFreq");
    Theme::setState (&rig_status, State::Warning);
    QCOMPARE (rig_status.grab ().toImage ().pixelColor (10, 10), QColor {"#ffa500"});
    Theme::setState (&rig_status, State::Error);
    QCOMPARE (rig_status.grab ().toImage ().pixelColor (10, 10), QColor {Qt::red});
    theme.apply (Theme::Id::Dark, qApp->font ());
    for (auto const& [state, light_fill] : light_colors)
      {
        Theme::setState (&button, state);
        auto const fill = button.grab ().toImage ().pixelColor (10, 10);
        QCOMPARE (fill, Theme::colors (state, Theme::Id::Dark).background);
        QVERIFY (Theme::contrastRatio (fill, Qt::black) < Theme::contrastRatio (light_fill, Qt::black));
      }
  }

  Q_SLOT void builtin_theme_pairs_have_readable_contrast ()
  {
    auto const passes = [] (StateColors const& colors) {
      auto const ratio = Theme::contrastRatio (colors.background, colors.foreground);
      return colors.background.isValid () && colors.foreground.isValid ()
        && colors.background.alpha () == 255 && colors.foreground.alpha () == 255
        && std::isfinite (ratio) && ratio >= 4.5;
    };
    QCOMPARE (Theme::contrastRatio (Qt::black, Qt::white), 21.0);
    QVERIFY (!passes ({Qt::yellow, Qt::white}));
    QVERIFY (passes ({Qt::yellow, Qt::black}));
    for (auto i = 0u; i < static_cast<unsigned> (Theme::Id::Count); ++i)
      {
        auto const cases = Theme::contrastPairs (static_cast<Theme::Id> (i));
        QVERIFY (!cases.isEmpty ());
        for (auto const& entry : cases)
          QVERIFY2 (passes (entry.colors), qPrintable (QStringLiteral ("Theme %1, %2").arg (i).arg (entry.name)));
      }
  }

  Q_SLOT void colorblind_operating_states_remain_distinct ()
  {
    using Vector = std::array<double, 3>;
    using Matrix = std::array<Vector, 3>;
    // Machado et al. severity 1.0, applied to linear RGB before gamut clipping.
    Matrix const protanopia {{{0.152286, 1.052583, -0.204868},
                             {0.114503, 0.786281, 0.099216},
                             {-0.003882, -0.048116, 1.051998}}};
    Matrix const deuteranopia {{{0.367322, 0.860646, -0.227968},
                               {0.280085, 0.672501, 0.047413},
                               {-0.011820, 0.042940, 0.968881}}};
    auto const dot = [] (Vector a, Vector b) {return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];};
    auto const simulate = [&] (QColor color, Matrix const& matrix) -> Vector {
      auto const linear = [] (double value) {
        return value <= .04045 ? value / 12.92 : std::pow ((value + .055) / 1.055, 2.4);
      };
      Vector const rgb {linear (color.redF ()), linear (color.greenF ()), linear (color.blueF ())};
      Vector vision {};
      for (auto i = 0u; i < vision.size (); ++i)
        vision[i] = std::clamp (dot (rgb, matrix[i]), 0., 1.);
      auto const lab = [] (double v) {
        return v > 216. / 24389. ? std::cbrt (v) : 841. / 108. * v + 4. / 29.;
      };
      auto const x = lab (dot (vision, {.4124564, .3575761, .1804375}) / .95047);
      auto const y = lab (dot (vision, {.2126729, .7151522, .0721750}));
      auto const z = lab (dot (vision, {.0193339, .1191920, .9503041}) / 1.08883);
      return {116. * y - 16., 500. * (x - y), 200. * (y - z)};
    };
    auto const distance = [] (Vector a, Vector b) {
      return std::hypot (a[0]-b[0], a[1]-b[1], a[2]-b[2]);
    };
    using State = Theme::State;
    std::array const states {State::Idle, State::Active, State::Warning, State::Waiting, State::Transmit};
    for (auto const& matrix : {protanopia, deuteranopia})
      {
        QVERIFY (distance (simulate (QColor {"#203020"}, matrix), simulate (QColor {"#243322"}, matrix)) < 20.);
        for (auto i = 0u; i < states.size (); ++i)
          for (auto j = i + 1; j < states.size (); ++j)
            {
              auto const a = Theme::colors (states[i], Theme::Id::ColorblindSafe).background;
              auto const b = Theme::colors (states[j], Theme::Id::ColorblindSafe).background;
              auto const separation = distance (simulate (a, matrix), simulate (b, matrix));
              QVERIFY2 (std::isfinite (separation) && separation >= 20.,
                        qPrintable (a.name () + " vs " + b.name () + ": " + QString::number (separation)));
            }
      }
  }

  Q_SLOT void night_mode_uses_red_only_and_themed_file_dialogs ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QVERIFY (theme.suppressStartupArtwork (Theme::Id::NightRed));
    QVERIFY (!theme.suppressStartupArtwork (Theme::Id::Dark));
    auto const flags = QFileDialog::DontResolveSymlinks;
    QCOMPARE (Theme::fileDialogOptions (flags), QFileDialog::Options {flags});
    theme.apply (Theme::Id::NightRed, font);
    QVERIFY (Theme::nightRendering ());
    QCOMPARE (Theme::fileDialogOptions (flags), flags | QFileDialog::DontUseNativeDialog);
    auto const is_red = [] (QColor color) {return color.isValid () && !color.green () && !color.blue ();};
    for (auto const& pair : Theme::contrastPairs (Theme::Id::NightRed))
      {
        QVERIFY2 (is_red (pair.colors.background), qPrintable (pair.name));
        QVERIFY2 (is_red (pair.colors.foreground), qPrintable (pair.name));
      }
    ThemeProgressBar bar {theme};
    bar.resize (160, 24);
    bar.setValue (50);
    auto image = bar.grab ().toImage ();
    QCOMPARE (image.pixelColor (image.width () / 16, image.height () / 4), Theme::colors (Theme::State::ReceiveProgress).background);
    QCOMPARE (image.pixelColor (image.width () * 7 / 8, image.height () / 4), Theme::progressTrackColors (Theme::State::ReceiveProgress).background);
    for (auto y = 0; y < image.height (); ++y)
      for (auto x = 0; x < image.width (); ++x)
        QVERIFY (is_red (image.pixelColor (x, y)));

    bar.setTransmitProgress (true);
    image = bar.grab ().toImage ();
    QCOMPARE (image.pixelColor (image.width () / 16, image.height () / 4), Theme::colors (Theme::State::TransmitProgress).background);

    for (auto const * name : {"pbAlerts", "test_PTT_push_button"})
      {
        QPushButton button {QStringLiteral ("Toggle")};
        button.setObjectName (QLatin1String {name});
        button.setCheckable (true);
        button.setChecked (true);
        button.resize (140, 32);
        auto const button_image = button.grab ().toImage ();
        for (auto y = 0; y < button_image.height (); ++y)
          for (auto x = 0; x < button_image.width (); ++x)
            QVERIFY2 (is_red (button_image.pixelColor (x, y)), name);
      }

    QLabel warning {QStringLiteral ("Silent feed")};
    Theme::setState (&warning, Theme::State::InvalidInput);
    warning.resize (140, 24);
    auto const warning_image = warning.grab ().toImage ();
    for (auto y = 0; y < warning_image.height (); ++y)
      for (auto x = 0; x < warning_image.width (); ++x)
        QVERIFY (is_red (warning_image.pixelColor (x, y)));
  }

  Q_SLOT void active_theme_is_independent_of_application_palette ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    for (auto id : {Theme::Id::Light, Theme::Id::Dark})
      {
        theme.apply (id, font);
        auto palette = qApp->palette ();
        auto const dark = id == Theme::Id::Dark;
        palette.setColor (QPalette::Window, dark ? Qt::white : Qt::black);
        palette.setColor (QPalette::WindowText, dark ? Qt::black : Qt::white);
        qApp->setPalette (palette);
        auto const separator = Theme::textColors (Theme::Text::Separator, id);
        auto const warning = Theme::colors (Theme::State::Warning, id);
        QCOMPARE (Theme::activeId (), id);
        QCOMPARE (Theme::textColors (Theme::Text::Separator).background, separator.background);
        QCOMPARE (Theme::textColors (Theme::Text::Separator).foreground, separator.foreground);
        QCOMPARE (Theme::colors (Theme::State::Warning).background, warning.background);
        QCOMPARE (Theme::colors (Theme::State::Warning).foreground, warning.foreground);
      }
  }

  Q_SLOT void jtty_ptt_pill_preserves_colors_and_typography ()
  {
    using State = Theme::State;
    struct Pill
    {
      State state;
      char const * name;
      StateColors light;
      StateColors dark;
    };
    Pill const rows[] {
      {State::Active, "jttyReceive", {QColor {"#99dd99"}, Qt::black},
       {QColor {"#244837"}, QColor {"#c3f1d1"}}},
      {State::Transmit, "jttyTransmit", {QColor {"#ff6666"}, Qt::black},
       {QColor {"#78343d"}, QColor {"#ffe5e8"}}},
      {State::Waiting, "jttyDiddle", {QColor {"#ffb266"}, Qt::black},
       {QColor {"#57371f"}, QColor {"#ffdfb5"}}},
      {State::Finishing, "jttyFinishing", {QColor {"#ff9999"}, Qt::black},
       {QColor {"#513042"}, QColor {"#f7d5df"}}},
    };
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QLabel pill;
    pill.setObjectName ("labelJttyPttState");
    pill.resize (160, 40);
    QLabel plain;
    plain.resize (pill.size ());
    for (auto id : {Theme::Id::Light, Theme::Id::Dark})
      {
        theme.apply (id, font);
        for (auto const& row : rows)
          {
            auto const& expected = id == Theme::Id::Dark ? row.dark : row.light;
            Theme::setState (&pill, row.state);
            QCOMPARE (pill.property ("wsjtxState").toString (), QString::fromLatin1 (row.name));
            QCOMPARE (pill.grab ().toImage ().pixelColor (20, 10), expected.background);
            QCOMPARE (pill.palette ().color (QPalette::WindowText), expected.foreground);
            QCOMPARE (pill.font ().pointSize (), 14);
            QVERIFY (pill.font ().bold ());
          }
        Theme::setState (&pill, State::Normal);
        QVERIFY (!pill.property ("wsjtxState").isValid ());
        QCOMPARE (pill.grab ().toImage ().pixelColor (20, 10), plain.grab ().toImage ().pixelColor (20, 10));
        QCOMPARE (pill.font (), plain.font ());
      }
  }

  Q_SLOT void main_window_chrome_uses_theme_colors_and_decoded_font ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QLabel utc;
    utc.setObjectName ("labUTC");
    utc.resize (80, 24);
    QLabel heading;
    heading.setObjectName ("lh_decodes_headings_label");
    heading.resize (180, 24);
    QLabel other_heading;
    other_heading.setObjectName ("rh_decodes_headings_label");
    QPlainTextEdit editor;
    QWidget * const controls[] {&heading, &other_heading, &editor};
    QFont decoded_font {font};
    decoded_font.setPointSize (font.pointSize () + 3);
    theme.apply (Theme::Id::Light, font);
    for (auto * control : controls)
      {
        control->ensurePolished ();
        set_widget_font_style (control, decoded_font);
      }
    for (bool dark : {false, true, false})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        auto const application_sheet = qApp->styleSheet ();
        for (auto * control : controls)
          QCOMPARE (control->font ().pointSize (), decoded_font.pointSize ());
        decoded_font.setPointSize (decoded_font.pointSize () + 1);
        for (auto * control : controls)
          {
            set_widget_font_style (control, decoded_font);
            QCOMPARE (control->styleSheet (), widget_font_stylesheet (control, decoded_font));
            QCOMPARE (control->font ().pointSize (), decoded_font.pointSize ());
          }
        QCOMPARE (qApp->styleSheet (), application_sheet);
        auto const readout = Theme::colors (Theme::State::Readout);
        QCOMPARE (utc.grab ().toImage ().pixelColor (10, 10), readout.background);
        QCOMPARE (utc.palette ().color (QPalette::WindowText), readout.foreground);
        auto const fill = heading.grab ().toImage ().pixelColor (10, 10);
        QCOMPARE (heading.font ().pointSize (), decoded_font.pointSize ());
        QVERIFY (fill != qApp->palette ().color (QPalette::Window));
        auto const text = heading.palette ().color (QPalette::WindowText);
        QVERIFY (Theme::contrastRatio (fill, text) >= 4.5);
      }
  }

  Q_SLOT void disabled_tx_percentage_uses_normal_colors_until_reenabled ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QSpinBox percentage;
    percentage.setObjectName ("sbTxPercent");
    QSpinBox ordinary;
    using State = Theme::State;
    for (bool dark : {false, true})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        Theme::setState (&percentage, State::Warning);
        auto const warning = Theme::colors (State::Warning);
        QCOMPARE (percentage.palette ().color (QPalette::Base), warning.background);
        percentage.setEnabled (false);
        ordinary.setEnabled (false);
        QCOMPARE (percentage.palette ().color (QPalette::Base), ordinary.palette ().color (QPalette::Base));
        QCOMPARE (percentage.palette ().color (QPalette::Text), ordinary.palette ().color (QPalette::Text));
        percentage.setEnabled (true);
        QCOMPARE (percentage.palette ().color (QPalette::Base), warning.background);
      }
  }

  Q_SLOT void transmit_message_state_overrides_shorthand_background ()
  {
    ScopedTestTheme theme;
    theme.apply (Theme::Id::Light, qApp->font ());
    QLineEdit editor;
    QComboBox tx5;
    tx5.setObjectName ("tx5");
    tx5.setEditable (true);
    using State = Theme::State;
    for (QWidget * control : {static_cast<QWidget *> (&editor), static_cast<QWidget *> (&tx5)})
      {
        update_dynamic_property (control, "wsjtxShorthand", true);
        for (auto state : {State::Warning, State::FreeText, State::Normal})
          {
            Theme::setState (control, state);
            control->ensurePolished ();
            auto const expected = Theme::colors (state == State::Normal ? State::Information : state, Theme::Id::Light);
            auto const * field = control == &tx5 ? tx5.lineEdit () : &editor;
            QCOMPARE (field->palette ().color (QPalette::Base), expected.background);
          }
      }
  }

  Q_SLOT void progress_text_contrasts_with_rendered_track_and_fill ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QProgressBar bar;
    bar.resize (100, 20);
    bar.setValue (50);
    bar.setTextVisible (false);
    using State = Theme::State;
    for (bool dark : {false, true})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        for (auto state : {State::TransmitProgress, State::ReceiveProgress})
          {
            Theme::setState (&bar, state);
            auto const image = bar.grab ().toImage ();
            auto const track = image.pixelColor (3 * image.width () / 4, image.height () / 2);
            auto const fill = image.pixelColor (image.width () / 4, image.height () / 2);
            auto const text = bar.palette ().color (QPalette::WindowText);
            QCOMPARE (fill, Theme::colors (state, dark ? Theme::Id::Dark : Theme::Id::Light).background);
            QVERIFY (track != fill);
            QVERIFY (Theme::contrastRatio (track, text) >= 4.5);
            QVERIFY (Theme::contrastRatio (fill, text) >= 4.5);
          }
      }
  }

#ifdef Q_OS_MACOS
  Q_SLOT void mac_progress_keeps_its_label_and_track_when_keying ()
  {
    ScopedTestTheme theme;
    theme.apply (Theme::Id::Light, qApp->font ());
    ThemeProgressBar bar {theme};
    bar.resize (150, 18);
    bar.setRange (0, 15);
    bar.setFormat ("%v/%m");
    bar.setTextVisible (false);

    auto image_at = [&] (int value) {
      bar.setValue (value);
      return bar.grab ().toImage ();
    };
    auto fill_rows = [] (QImage const& empty, QImage const& filled) {
      QVector<int> rows;
      int const x = filled.width () / 8;
      for (int y = 0; y < filled.height (); ++y)
        if (empty.pixelColor (x, y) != filled.pixelColor (x, y)) rows.append (y);
      return rows;
    };

    bar.setTransmitProgress (false);
    auto const rx_empty = image_at (0);
    auto const rx = image_at (7);
    bar.setTransmitProgress (true);
    auto const tx_empty = image_at (0);
    auto const tx = image_at (7);
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    QCOMPARE (bar.property ("wsjtxState").toString (), QStringLiteral ("transmitProgress"));
#else
    QVERIFY (!bar.property ("wsjtxState").isValid ());
#endif
    auto const rx_rows = fill_rows (rx_empty, rx);
    QVERIFY (!rx_rows.isEmpty ());
    QCOMPARE (fill_rows (tx_empty, tx), rx_rows);
    int const x = rx.width () / 8;
    int const y = rx_rows.at (rx_rows.size () / 2);
    auto const rx_fill = rx.pixelColor (x, y);
    auto const tx_fill = tx.pixelColor (x, y);
    QVERIFY (rx_fill.blue () > rx_fill.red ());
    QVERIFY (tx_fill.red () > tx_fill.blue ());
    bar.setTextVisible (true);
    QVERIFY (image_at (7) != tx);
    bar.setTextVisible (false);
    bar.setTransmitProgress (false);
    QCOMPARE (image_at (7), rx);
  }
#endif

  Q_SLOT void checked_jtty_macro_uses_application_theme ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    QPushButton button {QString (4, QChar {0x2588})};
    button.setProperty ("macroSet", QStringLiteral ("Run"));
    button.setCheckable (true);
    button.resize (120, 40);
    QColor const light_fill {"#0050c0"};
    for (bool dark : {false, true})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        button.setChecked (true);
        auto const image = button.grab ().toImage ();
        auto const fill = image.pixelColor (10, 10);
        if (!dark) QCOMPARE (fill, light_fill);
        else QVERIFY (fill != light_fill);
        double rendered_contrast {};
        for (int y = image.height () / 4; y < 3 * image.height () / 4; ++y)
          {
            for (int x = image.width () / 4; x < 3 * image.width () / 4; ++x)
              {
                rendered_contrast = std::max (rendered_contrast, Theme::contrastRatio (fill, image.pixelColor (x, y)));
              }
          }
        QVERIFY (rendered_contrast >= 4.5);
        button.setChecked (false);
        QVERIFY (button.grab ().toImage ().pixelColor (10, 10) != fill);
      }
    QVERIFY (button.styleSheet ().isEmpty ());
  }

  Q_SLOT void dark_themes_keep_unchecked_indicators_and_inputs_legible ()
  {
    ScopedTestTheme theme;
    auto const font = qApp->font ();
    auto const is_red = [] (QColor const& color) {
      return color.isValid () && !color.green () && !color.blue ();
    };

    for (auto id : {Theme::Id::Dark, Theme::Id::ColorblindSafe, Theme::Id::NightRed})
      {
        theme.apply (id, font);
        auto const window_color = qApp->palette ().color (QPalette::Window);
        auto const base_color = qApp->palette ().color (QPalette::Base);

        QCheckBox check_box {QStringLiteral ("Option")};
        check_box.resize (120, 28);
        QRadioButton radio_button {QStringLiteral ("Choice")};
        radio_button.resize (120, 28);
        QLineEdit line_edit;
        line_edit.resize (120, 28);
        QSpinBox spin_box;
        spin_box.resize (120, 28);
        QListWidget list;
        list.resize (180, 40);
        auto * row = new QListWidgetItem {QStringLiteral ("New Grid"), &list};
        row->setFlags (row->flags () | Qt::ItemIsUserCheckable);
        row->setCheckState (Qt::Unchecked);
        row->setBackground (Qt::black);

        auto const has_contrast = [&] (QWidget& widget, QRect const& probe) {
          if (!probe.isValid () || !widget.rect ().contains (probe)) return false;
          auto const image = widget.grab (probe).toImage ();
          for (int y = 0; y < image.height (); ++y)
            for (int x = 0; x < image.width (); ++x)
              {
                auto const color = image.pixelColor (x, y);
                if (Theme::contrastRatio (color, window_color) >= 3.0
                    && Theme::contrastRatio (color, base_color) >= 3.0
                    && (&widget != &list || Theme::contrastRatio (color, Qt::black) >= 3.0))
                  return true;
              }
          return false;
        };
        auto const button_indicator = [] (QAbstractButton& button, QStyle::SubElement element) {
          button.ensurePolished ();
          QStyleOptionButton option;
          option.initFrom (&button);
          return button.style ()->subElementRect (element, &option, &button);
        };
        QVERIFY (has_contrast (check_box, button_indicator (check_box, QStyle::SE_CheckBoxIndicator)));
        QVERIFY (has_contrast (radio_button, button_indicator (radio_button, QStyle::SE_RadioButtonIndicator)));

        list.ensurePolished ();
        list.doItemsLayout ();
        QStyleOptionViewItem option;
        option.initFrom (&list);
        option.widget = &list;
        option.rect = list.visualItemRect (row);
        option.features = QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
        option.checkState = row->checkState ();
        option.text = row->text ();
        auto const indicator = list.style ()->subElementRect (QStyle::SE_ItemViewItemCheckIndicator, &option, &list);
        QVERIFY (has_contrast (list, indicator.translated (list.viewport ()->mapTo (&list, QPoint {}))));

        auto const top_frame = [] (QWidget const& widget) {
          return QRect {widget.width () / 4, 0, widget.width () / 2, 1};
        };
        QVERIFY (has_contrast (line_edit, top_frame (line_edit)));
        QVERIFY (has_contrast (spin_box, top_frame (spin_box)));

        if (id != Theme::Id::NightRed) continue;
        for (QWidget * widget : {static_cast<QWidget *> (&check_box),
                                 static_cast<QWidget *> (&radio_button),
                                 static_cast<QWidget *> (&line_edit),
                                 static_cast<QWidget *> (&spin_box),
                                 static_cast<QWidget *> (&list)})
          {
            auto bounds = widget->rect ();
            if (widget == &spin_box)
              {
                bounds.setWidth (bounds.width () / 2);
                bounds = QStyle::visualRect (spin_box.layoutDirection (), spin_box.rect (), bounds);
              }
            auto const image = widget->grab (bounds).toImage ();
            for (int y = 0; y < image.height (); ++y)
              for (int x = 0; x < image.width (); ++x)
                QVERIFY2 (is_red (image.pixelColor (x, y)),
                          qPrintable (QStringLiteral ("%1 (%2,%3)=%4")
                            .arg (QLatin1String {widget->metaObject ()->className ()})
                            .arg (x).arg (y).arg (image.pixelColor (x, y).name ())));
          }
      }
  }

#ifdef Q_OS_WIN
  Q_SLOT void windows_theme_aligns_color_scheme_and_dark_chrome ()
  {
    if (QGuiApplication::platformName () != QStringLiteral ("windows"))
      QSKIP ("The Windows platform plugin is required");

    bool const win11 = QOperatingSystemVersion::current ()
      >= QOperatingSystemVersion {QOperatingSystemVersion::Windows, 10, 0, 22000};
    DWORD constexpr immersive_dark_mode = 20;
    auto const verify_dwm_dark = [win11] (QWidget const& widget, bool expected) {
      auto const hwnd = reinterpret_cast<HWND> (widget.internalWinId ());
      QVERIFY (hwnd);
      BOOL value {};
      auto const hr = DwmGetWindowAttribute (hwnd, immersive_dark_mode, &value, sizeof value);
      if (FAILED (hr))
        {
          QVERIFY2 (!win11, "DwmGetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE) failed on Windows 11");
          return;
        }
      QCOMPARE (value != FALSE, expected);
    };

    auto const font = qApp->font ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
    HIGHCONTRASTW hc {};
    hc.cbSize = sizeof hc;
    bool const high_contrast = SystemParametersInfoW (SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0)
      && (hc.dwFlags & HCF_HIGHCONTRASTON);
    auto const system_scheme = qApp->styleHints ()->colorScheme ();
#endif

    {
      ScopedTestTheme theme;
      QSignalSpy appearance_changes {&theme, &Theme::systemAppearanceChanged};

      QWidget main_window;
      main_window.setGeometry (80, 80, 320, 140);
      main_window.show ();

      QWidget hidden_window;
      hidden_window.setGeometry (120, 120, 260, 120);
      hidden_window.show ();
      hidden_window.hide ();

      QWidget unshown_window;
      QWidget frameless_window {nullptr, Qt::FramelessWindowHint};
      frameless_window.setGeometry (140, 140, 200, 100);
      frameless_window.show ();

      theme.apply (Theme::Id::Light, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (!high_contrast) QCOMPARE (qApp->styleHints ()->colorScheme (), Qt::ColorScheme::Light);
#endif
      verify_dwm_dark (main_window, false);

      // Explicit Dark must update live windows, new dialogs, and hidden windows
      // without creating native handles for never-shown windows or touching frameless ones.
      theme.apply (Theme::Id::Dark, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (!high_contrast) QCOMPARE (qApp->styleHints ()->colorScheme (), Qt::ColorScheme::Dark);
#endif
      QCOMPARE (unshown_window.internalWinId (), WId {0});
      verify_dwm_dark (main_window, true);
      verify_dwm_dark (frameless_window, false);

      QDialog dialog {&main_window};
      dialog.setGeometry (100, 100, 280, 120);
      dialog.show ();
      QCoreApplication::processEvents ();
      verify_dwm_dark (dialog, true);
      dialog.close ();

      hidden_window.show ();
      QCoreApplication::processEvents ();
      verify_dwm_dark (hidden_window, true);
      hidden_window.hide ();

      // Back-to-back queued ApplicationPaletteChange events must not revert dark frames.
      auto tweaked = qApp->palette ();
      tweaked.setColor (QPalette::AlternateBase, QColor {"#212121"});
      qApp->setPalette (tweaked);
      tweaked.setColor (QPalette::AlternateBase, QColor {"#222222"});
      qApp->setPalette (tweaked);
      QCoreApplication::processEvents ();
      verify_dwm_dark (main_window, true);

      // Colorblind Safe and Night Red both use dark native frames, and Night Red must
      // keep immersive dark mode enabled after queued palette events and when exiting to Dark.
      theme.apply (Theme::Id::ColorblindSafe, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (!high_contrast) QCOMPARE (qApp->styleHints ()->colorScheme (), Qt::ColorScheme::Dark);
#endif
      verify_dwm_dark (main_window, true);

      theme.apply (Theme::Id::NightRed, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (!high_contrast) QCOMPARE (qApp->styleHints ()->colorScheme (), Qt::ColorScheme::Dark);
#endif
      verify_dwm_dark (main_window, true);

      theme.apply (Theme::Id::Dark, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (!high_contrast) QCOMPARE (qApp->styleHints ()->colorScheme (), Qt::ColorScheme::Dark);
#endif
      verify_dwm_dark (main_window, true);

      // Follow system must clear the explicit override before reading the system scheme,
      // and neither Follow system nor explicit switches should emit spurious system changes.
      theme.apply (std::nullopt, font);
      QCoreApplication::processEvents ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      QCOMPARE (qApp->styleHints ()->colorScheme (), system_scheme);
      if (!high_contrast && system_scheme == Qt::ColorScheme::Light)
        {
          QCOMPARE (Theme::activeId (), Theme::Id::Light);
          verify_dwm_dark (main_window, false);
        }
      else if (!high_contrast && system_scheme == Qt::ColorScheme::Dark)
        {
          QCOMPARE (Theme::activeId (), Theme::Id::Dark);
          verify_dwm_dark (main_window, true);
        }
#endif
      // Ownership changes that keep the same resolved theme ID must still update cleanly
      // without emitting spurious systemAppearanceChanged notifications.
      auto const resolved = Theme::activeId ();
      theme.apply (resolved, font);
      QCoreApplication::processEvents ();
      theme.apply (std::nullopt, font);
      QCoreApplication::processEvents ();
      theme.apply (Theme::Id::Dark, font);
      QCoreApplication::processEvents ();
      verify_dwm_dark (main_window, true);
      theme.apply (std::nullopt, font);
      QCoreApplication::processEvents ();
      QCOMPARE (appearance_changes.count (), 0);
    }

#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
    // Destroying a Theme whose active override differs from the OS scheme must relinquish it.
    if (!high_contrast && system_scheme != Qt::ColorScheme::Unknown)
      {
        ApplicationAppearance const original;
        auto const restore = qScopeGuard ([&] {
          Theme {*qApp}.apply (original.id, original.font);
          qApp->setStyleSheet ({});
          if (!original.style.isEmpty () && qApp->style ()->objectName () != original.style)
            qApp->setStyle (original.style);
          qApp->setPalette (original.palette);
          qApp->setStyleSheet (original.sheet);
        });
        {
          Theme transient {*qApp};
          auto const opposite = system_scheme == Qt::ColorScheme::Light ? Theme::Id::Dark : Theme::Id::Light;
          transient.apply (opposite, font);
          QCOMPARE (qApp->styleHints ()->colorScheme (),
                    opposite == Theme::Id::Dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        }
        QCOMPARE (qApp->styleHints ()->colorScheme (), system_scheme);
      }
#endif

    {
      ApplicationAppearance original;
      qApp->setStyleSheet (QStringLiteral ("QPushButton { color: red; }"));
      ScopedTestTheme theme {std::move (original)};
      QWidget main_window;
      main_window.setGeometry (80, 80, 320, 140);
      main_window.show ();
      theme.apply (Theme::Id::Light, font);
      QCoreApplication::processEvents ();
      verify_dwm_dark (main_window, false);

      theme.apply (Theme::Id::Dark, font);
      QCoreApplication::processEvents ();
      verify_dwm_dark (main_window, true);
    }
  }

  Q_SLOT void theme_updates_live_windows_and_new_dialog_captions ()
  {
    if (!qEnvironmentVariableIsSet ("WSJTX_TEST_NATIVE_CHROME")
        || QGuiApplication::platformName () != QStringLiteral ("windows")
        || QOperatingSystemVersion::current () < QOperatingSystemVersion {QOperatingSystemVersion::Windows, 10, 0, 22000})
      {
        QSKIP ("A Windows 11 desktop test session is required");
      }
    DWORD session {};
    if (!ProcessIdToSessionId (GetCurrentProcessId (), &session) || session == 0)
      QSKIP ("An interactive Windows session is required");

    auto * screen = QGuiApplication::primaryScreen ();
    QVERIFY (screen);
    auto const origin = screen->availableGeometry ().topLeft () + QPoint {80, 80};
    auto const caption_pixel = [screen] (QWidget const& window) {
      auto const content = window.geometry ();
      auto const frame = window.frameGeometry ();
      auto const y = frame.top () + (content.top () - frame.top ()) / 2;
      auto const sample = screen->grabWindow (0, content.center ().x (), y, 1, 1).toImage ();
      return sample.isNull () ? QColor {} : sample.pixelColor (0, 0);
    };

    ScopedTestTheme theme;
    auto const font = qApp->font ();
    theme.apply (Theme::Id::Light, font);
    QWidget main_window {nullptr, Qt::WindowStaysOnTopHint};
    main_window.setGeometry (QRect {origin, QSize {380, 160}});
    main_window.show ();
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    auto const light_caption = caption_pixel (main_window);
    QVERIFY (light_caption.isValid ());

    auto const is_dark_caption = [&] (QColor const& actual) {
#if QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
      return actual == qApp->palette ().color (QPalette::Window);
#else
      return actual.isValid () && Theme::contrastRatio (actual, Qt::white) >= 7.0
        && Theme::contrastRatio (actual, light_caption) >= 3.0;
#endif
    };

    theme.apply (Theme::Id::Dark, font);
    QTRY_VERIFY (is_dark_caption (caption_pixel (main_window)));

    QDialog dialog {&main_window, Qt::Dialog | Qt::WindowStaysOnTopHint};
    dialog.setGeometry (QRect {origin + QPoint {20, 40}, QSize {320, 120}});
    dialog.show ();
    dialog.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&dialog));
    QTRY_VERIFY (is_dark_caption (caption_pixel (dialog)));
    dialog.close ();

    theme.apply (Theme::Id::NightRed, font);
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    QTRY_COMPARE (caption_pixel (main_window), QColor {"#100000"});
    QDialog night_dialog {&main_window, Qt::Dialog | Qt::WindowStaysOnTopHint};
    night_dialog.setWindowTitle (QStringLiteral ("Night caption"));
    night_dialog.setGeometry (QRect {origin + QPoint {20, 40}, QSize {320, 120}});
    night_dialog.show ();
    night_dialog.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&night_dialog));
    QTRY_COMPARE (caption_pixel (night_dialog), QColor {"#100000"});
    auto const caption_has_red_text = [&] {
      auto const frame = night_dialog.frameGeometry ();
      auto const height = night_dialog.geometry ().top () - frame.top ();
      auto const image = screen->grabWindow (0, frame.left () + 24, frame.top (), 145, height).toImage ();
      for (auto y = 0; y < image.height (); ++y)
        for (auto x = 0; x < image.width (); ++x)
          {
            auto const color = image.pixelColor (x, y);
            if (color.red () >= 0xe0 && color.green () <= 0x0c && color.blue () <= 0x0c) return true;
          }
      return false;
    };
    QTRY_VERIFY (caption_has_red_text ());
    night_dialog.close ();

    // Resetting Night Red back to Dark must restore dark chrome rather than light gray.
    theme.apply (Theme::Id::Dark, font);
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    QTRY_VERIFY (is_dark_caption (caption_pixel (main_window)));

    theme.apply (Theme::Id::Light, font);
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    // The system caption may pick up a different compositor tint after activation.
    auto const system_caption_restored = [&] {
      auto const actual = caption_pixel (main_window);
      return actual.isValid () && Theme::contrastRatio (actual, light_caption) < 1.1;
    };
    QTRY_VERIFY (system_caption_restored ());
  }
#endif

};

QTEST_MAIN (TestQtHelpers);

#include "test_qt_helpers.moc"
