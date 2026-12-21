#include "qt_helpers.hpp"

#include <QString>
#include <QStringView>
#include <QFont>
#include <QSettings>
#include <QWidget>
#include <QStyle>
#include <QVariant>
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QStringList>

#include <limits>

#if CMAKE_BUILD
#include "wsjtx_config.h"
#endif

bool serial_port_name_less (QString const& lhs, QString const& rhs)
{
  auto suffix_start = [] (QString const& name) {
    auto pos = name.size ();
    while (pos && name.at (pos - 1) >= QLatin1Char {'0'}
           && name.at (pos - 1) <= QLatin1Char {'9'}) --pos;
    return pos;
  };
  auto const lhs_start = suffix_start (lhs);
  auto const rhs_start = suffix_start (rhs);
  auto const prefix_order = QStringView {lhs}.left (lhs_start).compare (QStringView {rhs}.left (rhs_start));
  if (prefix_order) return prefix_order < 0;
  if (lhs_start == lhs.size () || rhs_start == rhs.size ()) return lhs < rhs;

  auto significant_digits = [] (QString const& name, decltype (lhs_start) position) {
    auto pos = position;
    while (pos < name.size () && name.at (pos) == QLatin1Char {'0'}) ++pos;
    return QStringView {name}.mid (pos);
  };
  auto const lhs_number = significant_digits (lhs, lhs_start);
  auto const rhs_number = significant_digits (rhs, rhs_start);
  // Comparing digits avoids overflow for long device identifiers.
  if (lhs_number.size () != rhs_number.size ()) return lhs_number.size () < rhs_number.size ();
  auto const number_order = lhs_number.compare (rhs_number);
  if (number_order) return number_order < 0;
  return lhs < rhs;
}

namespace
{
  QString qt5_font_description (QString const& description)
  {
    auto fields = description.split (',');
    if (fields.size () < 16) return description;

    // Qt 6 stores OpenType weights. Qt 5 uses the closest legacy weight
    // and expects the optional style name directly after the first ten fields.
    static constexpr int weights[] = {0, 12, 25, 50, 57, 63, 75, 81, 87};
    auto const weight = qBound (100, fields.at (4).toInt (), 900);
    // The nine Qt 6 weights run from 100 to 900, with ties rounded down.
    auto const nearest = (weight + 49) / 100;
    fields[4] = QString::number (weights[nearest - 1]);
    auto legacy = fields.mid (0, 10);
    if (!fields.value (16).isEmpty ()) legacy.append (fields.at (16));
    return legacy.join (',');
  }
}

QString font_setting (QSettings const& settings, QString const& key, QString const& fallback)
{
  auto const description = settings.value (key, fallback).toString ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  // An older release may have changed the font since Qt 6 saved extra attributes.
  auto const extended = settings.value (key + "Qt6").toString ();
  if (!extended.isEmpty () && qt5_font_description (extended) == description) return extended;
  return description;
#else
  return qt5_font_description (description);
#endif
}

void set_font_setting (QSettings& settings, QString const& key, QFont const& font)
{
  auto const description = font.toString ();
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  settings.setValue (key, qt5_font_description (description));
  settings.setValue (key + "Qt6", description);
#else
  auto const previous = settings.value (key).toString ();
  if (previous != description)
    {
      if (qt5_font_description (previous) == description)
        settings.setValue (key + "Qt6", previous);
      else
        settings.remove (key + "Qt6");
    }
  settings.setValue (key, description);
#endif
}

QString font_as_stylesheet (QFont const& font)
{
  QString font_weight;
  switch (font.weight ())
    {
    case QFont::Light: font_weight = "light"; break;
    case QFont::Normal: font_weight = "normal"; break;
    case QFont::DemiBold: font_weight = "demibold"; break;
    case QFont::Bold: font_weight = "bold"; break;
    case QFont::Black: font_weight = "black"; break;
    default: break;
    }
  return QString {
      " font-family: %1;\n"
      " font-size: %2pt;\n"
      " font-style: %3;\n"
      " font-weight: %4;\n"}
  .arg (font.family ())
     .arg (font.pointSize ())
     .arg (font.styleName ())
     .arg (font_weight);
}

QString main_window_style_sheet ([[maybe_unused]] bool uses_fusion_style, QFont const& font)
{
  QFont prominentFont {font};
  if (font.pointSizeF () > 0.) prominentFont.setPointSizeF (font.pointSizeF () * 1.6);
  else if (font.pixelSize () > 0) prominentFont.setPixelSize (qRound (font.pixelSize () * 1.6));
  auto styleSheet = "* {" + font_as_stylesheet (font) + '}'
    + "\nQLabel#labDialFreq, QLabel#labUTC {" + font_as_stylesheet (prominentFont) + '}';
#ifdef Q_OS_MACOS
  if (!uses_fusion_style)
    {
      styleSheet += "\nQPushButton[wsjtxCompact=\"true\"] {"
        "border: 1px solid palette(mid); border-radius: 4px; padding: 3px 6px; "
        "background-color: palette(button); color: palette(button-text);}"
        "\nQPushButton[wsjtxCompact=\"true\"]:focus {border-color: palette(highlight);}"
        "\nQPushButton[wsjtxCompact=\"true\"]:pressed {background-color: palette(midlight);}"
        "\nQPushButton[wsjtxCompact=\"true\"]:disabled {color: palette(mid);}";
    }
#endif
  return styleSheet;
}

QString widget_font_stylesheet (QWidget const * widget, QFont const& font)
{
  // Scoped to the widget's own type. A selector-less stylesheet is inherited
  // by children, and a tooltip's label is one of them: the Tx box's
  // decoded-text font was reaching its tooltip and rendering it monospace.
  return QString {widget->metaObject ()->className ()}
    + " {" + font_as_stylesheet (font) + '}';
}

void set_widget_font_style (QWidget * widget, QFont const& font)
{
  auto const sheet = widget_font_stylesheet (widget, font);
  if (widget->styleSheet () != sheet) widget->setStyleSheet (sheet);
}

void update_dynamic_property (QWidget * widget, char const * property, QVariant const& value)
{
  if (widget->property (property) == value) return;
  widget->setProperty (property, value);
  widget->style ()->unpolish (widget);
  widget->style ()->polish (widget);
  widget->update ();
}

namespace
{
enum class DateTimeAlignment
{
  earlier,
  nearest
};

QDateTime align_date_time (QDateTime dt, int milliseconds, DateTimeAlignment alignment)
{
  if (!dt.isValid () || milliseconds <= 0)
    {
      return {};
    }

  auto const interval = static_cast<qint64> (milliseconds);
  auto const timestamp = dt.toMSecsSinceEpoch ();
  auto remainder = timestamp % interval;
  if (remainder < 0)
    {
      remainder += interval;
    }

  auto offset = -remainder;
  if (alignment == DateTimeAlignment::nearest && remainder >= interval - remainder)
    {
      offset = interval - remainder;
    }

  if ((offset > 0 && timestamp > std::numeric_limits<qint64>::max () - offset)
      || (offset < 0 && timestamp < std::numeric_limits<qint64>::min () - offset))
    {
      return {};
    }

  dt.setMSecsSinceEpoch (timestamp + offset);
  return dt;
}
}

QDateTime qt_round_date_time_to (QDateTime dt, int milliseconds)
{
  return align_date_time (dt, milliseconds, DateTimeAlignment::nearest);
}

QDateTime qt_truncate_date_time_to (QDateTime dt, int milliseconds)
{
  return align_date_time (dt, milliseconds, DateTimeAlignment::earlier);
}

namespace
{
QDir legacy_app_sounds_directory ()
{
#if defined (__APPLE__)
  return QDir {QCoreApplication::applicationDirPath () + "/../Resources/sounds"};
#else
  return QDir {QCoreApplication::applicationDirPath () + "/sounds"};
#endif
}

QString normalized_app_sounds_child (QString const& subdirectory)
{
  auto child = subdirectory.trimmed ();
  child.replace (QChar {'\\'}, QChar {'/'});
  while (child.startsWith (QChar {'/'}))
    {
      child.remove (0, 1);
    }
  return QDir::cleanPath (child);
}

bool normalized_app_sounds_child_is_safe (QString const& child)
{
  return child.isEmpty () || child == "."
    || (!QDir::isAbsolutePath (child) && child != ".." && !child.startsWith ("../"));
}
}

QDir resolve_installed_data_directory (QString const& application_directory,
                                       QString const& configured_data_destination,
                                       QString const& relative_application_root)
{
  if (QDir::isAbsolutePath (configured_data_destination))
    {
      return QDir {QDir::cleanPath (configured_data_destination)};
    }

  QDir application {application_directory};
  auto const destination = QDir::cleanPath (
    application.absoluteFilePath (relative_application_root + QChar {'/'} + configured_data_destination));
  return QDir {destination};
}

QDir installed_data_directory ()
{
#if CMAKE_BUILD
#if defined (Q_OS_MACOS)
  auto const relative_application_root = QStringLiteral ("../../..");
#else
  auto const relative_application_root = QStringLiteral ("..");
#endif
  return resolve_installed_data_directory (QCoreApplication::applicationDirPath (),
                                           QString::fromUtf8 (WSJT_DATA_DESTINATION),
                                           relative_application_root);
#else
  return QDir {QCoreApplication::applicationDirPath ()};
#endif
}

QDir preferred_sounds_directory (QDir const& canonical_directory, QDir const& legacy_directory)
{
  if (canonical_directory.exists ())
    {
      return canonical_directory;
    }
  if (legacy_directory.exists ())
    {
      return legacy_directory;
    }
  return canonical_directory;
}

QDir app_sounds_directory ()
{
  auto const legacy_directory = legacy_app_sounds_directory ();
#if defined (Q_OS_LINUX)
  return preferred_sounds_directory (QDir {installed_data_directory ().absoluteFilePath ("sounds")},
                                     legacy_directory);
#else
  return legacy_directory;
#endif
}

QString voice_manifest_path (QDir const& canonical_directory, QDir const& legacy_directory)
{
  for (auto const& directory : {canonical_directory, legacy_directory})
    {
      QFile manifest {directory.absoluteFilePath ("voices.dat")};
      if (manifest.open (QIODevice::ReadOnly | QIODevice::Text))
        {
          return manifest.fileName ();
        }
    }
  return {};
}

QString app_voice_manifest_path ()
{
  auto const legacy_directory = legacy_app_sounds_directory ();
#if defined (Q_OS_LINUX)
  return voice_manifest_path (QDir {installed_data_directory ().absoluteFilePath ("sounds")},
                              legacy_directory);
#else
  return voice_manifest_path (legacy_directory, legacy_directory);
#endif
}

bool app_sounds_subdirectory_is_safe (QString const& subdirectory)
{
  return normalized_app_sounds_child_is_safe (normalized_app_sounds_child (subdirectory));
}

bool parse_app_voice_entry (QString const& record, QString& subdirectory, QString& display_name)
{
  auto const fields = record.split (QChar {'|'});
  if (fields.size () != 2)
    {
      return false;
    }

  auto const candidate_subdirectory = fields.at (0).trimmed ();
  auto const candidate_display_name = fields.at (1).trimmed ();
  auto const normalized_subdirectory = normalized_app_sounds_child (candidate_subdirectory);
  if (normalized_subdirectory.isEmpty () || normalized_subdirectory == "."
      || candidate_display_name.isEmpty ()
      || !normalized_app_sounds_child_is_safe (normalized_subdirectory))
    {
      return false;
    }

  subdirectory = normalized_subdirectory;
  display_name = candidate_display_name;
  return true;
}

QDir sounds_subdirectory (QDir const& root_directory, QString const& subdirectory)
{
  auto const root = QDir::cleanPath (root_directory.absolutePath ());
  auto const child = normalized_app_sounds_child (subdirectory);

  if (!normalized_app_sounds_child_is_safe (child) || child.isEmpty () || child == ".")
    {
      return QDir {root};
    }

  auto const path = QDir::cleanPath (QDir {root}.absoluteFilePath (child));
  if (path != root && !path.startsWith (root + QChar {'/'}))
    {
      return QDir {root};
    }
  return QDir {path};
}

int next_cyclic_index (int current_index, int item_count)
{
  if (item_count <= 0)
    {
      return -1;
    }

  return (current_index + 1) % item_count;
}

namespace
{
  bool has_wide_bom (QIODevice& file)
  {
    auto const prefix = file.peek (4);
    return prefix.startsWith ("\xff\xfe") || prefix.startsWith ("\xfe\xff")
      || prefix == QByteArrayLiteral ("\0\0\xfe\xff");
  }
}

std::optional<QString> read_qso_text (QFileDevice& file)
{
  auto const wide = has_wide_bom (file);
  if (file.error () != QFileDevice::NoError) return std::nullopt;
  if (wide)
    {
      QTextStream stream {&file};
      auto text = stream.readAll ();
      if (file.error () != QFileDevice::NoError || stream.status () != QTextStream::Ok) return std::nullopt;
      return text;
    }

  auto bytes = file.readAll ();
  if (file.error () != QFileDevice::NoError) return std::nullopt;
  if (bytes.startsWith ("\xef\xbb\xbf")) bytes.remove (0, 3);
  auto text = QString::fromUtf8 (bytes);
  if (!text.contains (QChar::ReplacementCharacter)) return text;

  // A Qt 5 log can contain local-code-page lines followed by UTF-8 appends.
  text.clear ();
  for (decltype (bytes.size ()) start = 0; start < bytes.size (); )
    {
      auto end = bytes.indexOf ('\n', start);
      if (end < 0) end = bytes.size ();
      else ++end;
      auto const line = QByteArray::fromRawData (bytes.constData () + start, end - start);
      auto decoded = QString::fromUtf8 (line);
      if (decoded.contains (QChar::ReplacementCharacter) && decoded.toUtf8 () != line)
        decoded = QString::fromLocal8Bit (line);
      text += decoded;
      start = end;
    }
  return text;
}

bool append_qso_comment (QString const& path, QString const& comment)
{
  QFile file {path};
  if (!file.open (QIODevice::ReadWrite | QIODevice::Append | QIODevice::Text)
      || !file.seek (0)) return false;
  QTextStream out {&file};
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
  out.setCodec ("UTF-8");
#endif
  // Start a new list with a blank choice and keep hand-edited lines separate.
  if (has_wide_bom (file))
    {
      auto const previous = out.readAll ();
      if (!previous.endsWith ('\n')) out << '\n';
    }
  else
    {
      if (file.size () && !file.seek (file.size () - 1)) return false;
      if (file.read (1) != "\n") out << '\n';
    }
  out << comment << '\n';
  out.flush ();
  return out.status () == QTextStream::Ok && file.flush ();
}

QString writable_file_path (QDir const& writable_dir, QString const& file_name)
{
  return writable_dir.absoluteFilePath (file_name);
}

QString writable_override_or_installed_file_path (QDir const& writable_dir, QDir const& installed_dir,
                                                  QString const& file_name)
{
  auto writable_path = writable_file_path (writable_dir, file_name);
  return QFileInfo::exists (writable_path) ? writable_path : installed_dir.absoluteFilePath (file_name);
}

bool ensure_parent_directory (QString const& file_path)
{
  return QDir {}.mkpath (QFileInfo {file_path}.absolutePath ());
}
