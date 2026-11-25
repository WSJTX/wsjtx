#include <QtTest>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QLabel>
#include <QPixmap>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QStyle>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "qt_helpers.hpp"
#include "widgets/Theme.hpp"

#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
#include <QDialog>
#include <QOperatingSystemVersion>
#include <QScreen>
#include <QtCore/qt_windows.h>
#endif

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
    auto const original_font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    Theme theme {*qApp};
    auto const restore_appearance = qScopeGuard ([&] {
      theme.apply (Theme::Id::Light, original_font);
      qApp->setStyleSheet (original_sheet);
    });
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
#ifdef Q_OS_MAC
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
    auto const original_palette = qApp->palette ();
    auto const original_style = qApp->style ()->objectName ();
    auto const original_font = qApp->font ();
    auto const original_sheet = qApp->styleSheet ();
    auto const restore_appearance = qScopeGuard ([&] {
      qApp->setStyleSheet (original_sheet);
      qApp->setStyle (original_style);
      qApp->setPalette (original_palette);
      qApp->setFont (original_font);
    });
    auto startup_palette = original_palette;
    startup_palette.setColor (QPalette::Window, dark_startup ? Qt::black : Qt::white);
    startup_palette.setColor (QPalette::WindowText, dark_startup ? Qt::white : Qt::black);
    qApp->setPalette (startup_palette);
    auto const expected_startup_palette = qApp->palette ();
    Theme theme {*qApp};
    theme.apply (Theme::Id::Light, original_font);
    auto const light_style = dark_startup ? QStringLiteral ("fusion") : original_style;
    auto const light_palette = dark_startup ? QPalette {QColor {"#efefef"}} : expected_startup_palette;
    QCOMPARE (qApp->palette (), light_palette);
    theme.apply (Theme::Id::Dark, original_font);
    QWidget window;
    QCOMPARE (qApp->palette ().color (QPalette::Window), QColor {"#202020"});
    QCOMPARE (window.palette ().color (QPalette::Window), QColor {"#202020"});
    theme.apply (Theme::Id::Light, original_font);
    qApp->setStyleSheet ({});
    QCOMPARE (qApp->style ()->objectName (), light_style);
    QCOMPARE (qApp->palette (), light_palette);
    QCOMPARE (window.palette ().color (QPalette::Window), light_palette.color (QPalette::Window));
  }

  Q_SLOT void custom_stylesheet_replaces_builtin_rules_and_resolves_relative_assets ()
  {
    QTemporaryDir files;
    QVERIFY (files.isValid ());
    QColor const marker_color {199, 37, 81};
    QPixmap marker {4, 4};
    marker.fill (marker_color);
    QVERIFY (marker.save (files.filePath ("marker.png")));
    QFile file {files.filePath ("custom.qss")};
    QVERIFY (file.open (QIODevice::WriteOnly));
    file.write ("QPushButton { color: #4321ab; border: 0; "
                "background-color: black; background-image: url(marker.png); }");
    file.close ();

    auto const original_directory = QDir::currentPath ();
    QVERIFY (QDir::setCurrent (files.path ()));
    qApp->setStyleSheet ("file:///custom.qss");
    Theme theme {*qApp};
    QVERIFY (theme.hasExternalStyleSheet ());
    QVERIFY (QDir::setCurrent (original_directory));

    auto const font = qApp->font ();
    for (bool dark : {false, true, false})
      {
        theme.apply (dark ? Theme::Id::Dark : Theme::Id::Light, font);
        QCOMPARE (qApp->styleSheet (), "file:///" + file.fileName ());
        QPushButton button;
        button.ensurePolished ();
        button.resize (80, 30);
        QCOMPARE (button.palette ().color (QPalette::ButtonText), QColor {"#4321ab"});
        QCOMPARE (button.grab ().toImage ().pixelColor (10, 10), marker_color);
      }
    qApp->setStyleSheet ({});
  }

#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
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

    Theme theme {*qApp};
    auto const font = qApp->font ();
    QWidget main_window {nullptr, Qt::WindowStaysOnTopHint};
    main_window.setGeometry (QRect {origin, QSize {380, 160}});
    main_window.show ();
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    auto const light_caption = caption_pixel (main_window);
    QVERIFY (light_caption.isValid ());

    theme.apply (Theme::Id::Dark, font);
    auto const dark_caption = qApp->palette ().color (QPalette::Window);
    QTRY_COMPARE (caption_pixel (main_window), dark_caption);

    QDialog dialog {&main_window, Qt::Dialog | Qt::WindowStaysOnTopHint};
    dialog.setGeometry (QRect {origin + QPoint {20, 40}, QSize {320, 120}});
    dialog.show ();
    dialog.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&dialog));
    QTRY_COMPARE (caption_pixel (dialog), dark_caption);
    dialog.close ();

    theme.apply (Theme::Id::Light, font);
    main_window.activateWindow ();
    QVERIFY (QTest::qWaitForWindowActive (&main_window));
    // The system caption may pick up a different compositor tint after activation.
    auto const system_caption_restored = [&] {
      auto const actual = caption_pixel (main_window);
      return actual.isValid () && Theme::contrastRatio (actual, light_caption) < 1.1;
    };
    QTRY_VERIFY (system_caption_restored ());
    qApp->setStyleSheet ({});
  }
#endif

};

QTEST_MAIN (TestQtHelpers);

#include "test_qt_helpers.moc"
