#include <QApplication>
#include <QBrush>
#include <QDebug>
#include <QFont>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimeZone>

#include <stdexcept>

#include "Configuration.hpp"
#include "MetaDataRegistry.hpp"
#include "MultiSettings.hpp"
#include "Radio.hpp"
#include "WFPalette.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "models/FrequencyList.hpp"
#include "models/StationList.hpp"
#include "qt_helpers.hpp"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () {return 0;}

namespace
{
  QString const alternate_name = QString::fromUtf8 ("Portable caf\xc3\xa9");
  QString const unicode_text = QString::fromUtf8 ("Antenna caf\xc3\xa9 / \xe6\x9d\xb1\xe4\xba\xac");

  void require (bool condition, char const * message)
  {
    if (!condition) throw std::runtime_error {message};
  }

  FrequencyList_v2_101::FrequencyItems frequencies ()
  {
    return {{14074000, Modes::FT8, IARURegions::R2, unicode_text, "interchange",
             QDateTime {QDate {2026, 1, 2}, QTime {3, 4, 5},
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
               QTimeZone {QTimeZone::UTC}}, {}, true}};
#else
               Qt::UTC}, {}, true}};
#endif
  }

  StationList::Stations stations ()
  {
    return {{"20m", -120, unicode_text}};
  }

  DecodeHighlightingModel::HighlightItems highlights ()
  {
    return {{DecodeHighlightingModel::Highlight::MyCall, true,
             QBrush {QColor {12, 34, 56}}, QBrush {QColor {210, 220, 230}}}};
  }

  void write_profile (QSettings& settings, QString const& prefix, QString const& label)
  {
    settings.setValue (prefix + "Label", label);
    settings.setValue (prefix + "Description", unicode_text);
    settings.setValue (prefix + "Frequencies", QVariant::fromValue (frequencies ()));
    settings.setValue (prefix + "OldFrequencies", QVariant::fromValue (
      FrequencyList_v2::FrequencyItems {{7074000, Modes::FT8, IARURegions::R1}}));
    settings.setValue (prefix + "OriginalFrequencies", QVariant::fromValue (
      FrequencyList::FrequencyItems {{14076000, Modes::JT65}}));
    settings.setValue (prefix + "V15Frequencies", QVariant::fromValue (
      Radio::Frequencies {7076000, 14076000}));
    settings.setValue (prefix + "Stations", QVariant::fromValue (stations ()));
    settings.setValue (prefix + "Highlights", QVariant::fromValue (highlights ()));
    settings.setValue (prefix + "Palette", QVariant::fromValue (
      WFPalette::Colours {QColor {1, 2, 3}, QColor {210, 220, 230}}));
    settings.setValue (prefix + "DataMode", QVariant::fromValue (Configuration::data_mode_data));
    QFont font {"Sans Serif", 11, QFont::DemiBold, true};
    font.setStyleName ("SemiBold Italic");
    set_font_setting (settings, prefix + "Font", font);
    settings.setValue (prefix + "Geometry", QByteArray::fromHex ("000102ff807f"));
  }

  void verify_profile (QSettings& settings, QString const& label)
  {
    QString const prefix {"Configuration/"};
    require (settings.value (prefix + "Label").toString () == label, "Profile selection changed");
    require (settings.value (prefix + "Description").toString () == unicode_text, "INI UTF-8 text changed");
    require (settings.value (prefix + "Frequencies").value<FrequencyList_v2_101::FrequencyItems> ()
             == frequencies (), "Frequency variant changed");
    auto const old = settings.value (prefix + "OldFrequencies").value<FrequencyList_v2::FrequencyItems> ();
    require (old.size () == 1 && old[0].frequency_ == 7074000
             && old[0].mode_ == Modes::FT8 && old[0].region_ == IARURegions::R1,
             "Legacy frequency variant changed");
    auto const original = settings.value (prefix + "OriginalFrequencies").value<FrequencyList::FrequencyItems> ();
    require (original.size () == 1 && original[0].frequency_ == 14076000
             && original[0].mode_ == Modes::JT65, "Original frequency variant changed");
    require (settings.value (prefix + "V15Frequencies").value<Radio::Frequencies> ()
             == Radio::Frequencies {7076000, 14076000}, "v1.5 frequency list variant changed");
    require (settings.value (prefix + "Stations").value<StationList::Stations> () == stations (),
             "Station variant changed");
    require (settings.value (prefix + "Highlights").value<DecodeHighlightingModel::HighlightItems> ()
             == highlights (), "Highlight variant changed");
    require (settings.value (prefix + "Palette").value<WFPalette::Colours> ()
             == WFPalette::Colours {QColor {1, 2, 3}, QColor {210, 220, 230}},
             "Palette variant changed");
    require (settings.value (prefix + "DataMode").value<Configuration::DataMode> ()
             == Configuration::data_mode_data, "Enum variant changed");
    QFont font;
    auto const description = settings.value (prefix + "Font").toString ();
    require (description.count (',') == 10 && description.section (',', 4, 4) == "63",
             "The font must be readable by Qt 5 releases");
    require (font.fromString (description) && font.family () == "Sans Serif"
             && font.pointSize () == 11 && font.weight () == QFont::DemiBold
             && font.italic () && font.styleName () == "SemiBold Italic", "Font changed");
    require (settings.value (prefix + "Geometry").toByteArray ()
             == QByteArray::fromHex ("000102ff807f"), "Binary geometry changed");
  }

  void write_file (QString const& path)
  {
    MultiSettings profiles {{}, path};
    auto& settings = *profiles.settings ();
    settings.clear ();
    settings.setValue ("MultiSettings/CurrentName", "Default");
    write_profile (settings, "Configuration/", "Default");
    write_profile (settings, "MultiSettings/" + alternate_name + "/Configuration/", alternate_name);
    settings.sync ();
    require (settings.status () == QSettings::NoError, "Cannot write profile fixture");
  }

  void check_legacy_escaped_ini (QString const& path)
  {
    {
      QFile file {path};
      require (file.open (QIODevice::WriteOnly), "Cannot create legacy INI fixture");
      QByteArray const contents {"[Configuration]\nDescription=Antenna caf\\xe9 / \\x6771\\x4eac\n"};
      require (file.write (contents) == contents.size (), "Cannot write legacy INI fixture");
    }
    MultiSettings profiles {{}, path};
    require (profiles.settings ()->value ("Configuration/Description").toString () == unicode_text,
             "Legacy escaped INI text changed");
  }

  void check_font_compatibility (QString const& path)
  {
    QSettings settings {path, QSettings::IniFormat};
    QString const key {"Configuration/Font"};
    // Earlier Qt 6 releases wrote the full description under the original key.
    settings.setValue (key, "Courier,17,-1,5,700,1,0,0,0,0,0,0,0,0,125,1,Bold Italic,0,0");
    QFont font;
    require (font.fromString (font_setting (settings, key)) && font.weight () == QFont::Bold
             && font.styleName () == "Bold Italic", "Cannot import Qt 6 font");
    set_font_setting (settings, key, font);
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    QFont restored;
    require (restored.fromString (font_setting (settings, key)) && restored.stretch () == 125,
             "Qt 6 font attributes lost");
#endif
    settings.setValue (key, "Courier,12,-1,5,50,0,0,0,0,0");
    require (font.fromString (font_setting (settings, key)) && font.pointSize () == 12
             && font.weight () == QFont::Normal, "Qt 5 font change ignored");
  }

  void check_file (QString const& path, bool rewrite)
  {
    for (auto const& name : {QString {"Default"}, alternate_name, QString {"Default"}})
      {
        MultiSettings profiles {name, path};
        require (profiles.configuration_name () == name, "Named profile could not be selected");
        auto& settings = *profiles.settings ();
        verify_profile (settings, name);
        if (rewrite)
          {
            QFont font;
            require (font.fromString (font_setting (settings, "Configuration/Font")), "Cannot read font");
            set_font_setting (settings, "Configuration/Font", font);
            for (auto const& key : settings.allKeys ())
              settings.setValue (key, settings.value (key));
          }
        settings.sync ();
        require (settings.status () == QSettings::NoError, "Cannot persist profile interchange");
      }
  }
}

int main (int argc, char * argv[])
{
  QApplication app {argc, argv};
  app.setApplicationName ("test_settings_interchange");
  Radio::register_types ();
  register_types ();
  try
    {
      if (argc == 1)
        {
          QTemporaryDir directory;
          require (directory.isValid (), "Cannot create profile fixture directory");
          check_legacy_escaped_ini (directory.filePath ("legacy.ini"));
          check_font_compatibility (directory.filePath ("font.ini"));
          auto const path = directory.filePath ("settings.ini");
          write_file (path);
          check_file (path, true);
          check_file (path, false);
        }
      else
        {
          require (argc == 3, "Usage: test_settings_interchange [write|rewrite|read FILE]");
          QString const mode = QString::fromLocal8Bit (argv[1]);
          QString const path = QString::fromLocal8Bit (argv[2]);
          if (mode == "write") write_file (path);
          else if (mode == "rewrite" || mode == "read") check_file (path, mode == "rewrite");
          else throw std::runtime_error {"Unknown profile interchange mode"};
        }
      return 0;
    }
  catch (std::exception const& error)
    {
      qCritical () << error.what ();
      return 1;
    }
}
