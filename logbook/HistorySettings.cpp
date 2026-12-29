#include "HistorySettings.hpp"

#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QSettings>

#include "SettingsGroup.hpp"
#include "qt_helpers.hpp"

#include "moc_HistorySettings.cpp"

namespace
{
  QString normalize_custom_adif_log (QString custom, QDir const& writeable_data_dir)
  {
    custom = custom.trimmed ();
    return custom.isEmpty ()
      ? QString {}
      : QDir::cleanPath (writeable_data_dir.absoluteFilePath (custom));
  }
}

QString history_path_key (QString path)
{
#ifdef Q_OS_WIN
  path = path.toCaseFolded ();
#endif
  return path;
}

QString resolve_adif_log_path (QString const& custom, QDir const& writeable_data_dir)
{
  auto const normalized = normalize_custom_adif_log (custom, writeable_data_dir);
  return normalized.isEmpty ()
    ? writable_file_path (writeable_data_dir, "wsjtx_log.adi")
    : normalized;
}

QStringList normalize_history_files (QStringList const& files, QString const& primary_path)
{
  QStringList result;
  QSet<QString> seen {history_path_key (QDir::cleanPath (QFileInfo {primary_path}.absoluteFilePath ()))};
  for (auto const& path : files)
    {
      if (path.isEmpty ()) continue;
      auto absolute = QDir::cleanPath (QFileInfo {path}.absoluteFilePath ());
      auto key = history_path_key (absolute);
      if (!seen.contains (key))
        {
          seen.insert (key);
          result.append (absolute);
        }
    }
  return result;
}

HistoryFolders normalize_history_folders (HistoryFolders const& folders)
{
  HistoryFolders result;
  QSet<QString> seen;
  for (auto const& folder : folders)
    {
      if (folder.path.isEmpty ()) continue;
      auto absolute = QDir::cleanPath (QFileInfo {folder.path}.absoluteFilePath ());
      auto key = history_path_key (absolute);
      if (!seen.contains (key))
        {
          seen.insert (key);
          result.append ({absolute, folder.include_subfolders});
        }
    }
  return result;
}

HistorySettingsStore::HistorySettingsStore (DataDirectories data_dirs, QObject * parent)
  : QObject {parent}
  , data_dirs_ {std::move (data_dirs)}
{
}

HistorySettings HistorySettingsStore::normalize (HistorySettings settings) const
{
  settings.adif_log_file = normalize_custom_adif_log (settings.adif_log_file, data_dirs_.writeable_data_dir);
  auto const primary = resolve_adif_log_path (settings.adif_log_file, data_dirs_.writeable_data_dir);
  settings.supplemental_history_files = normalize_history_files (settings.supplemental_history_files, primary);
  settings.supplemental_history_folders = normalize_history_folders (settings.supplemental_history_folders);
  return settings;
}

void HistorySettingsStore::load (QSettings& root, DataDirectories const& data_dirs)
{
  data_dirs_ = data_dirs;
  SettingsGroup g {&root, "Configuration"};
  HistorySettings loaded;
  loaded.highlight_by_mode = root.value ("HighlightByMode", false).toBool ();
  loaded.adif_log_file = root.value ("AdifLogFile").toString ();
  loaded.supplemental_history_files = root.value ("SupplementalHistoryFiles").toStringList ();
  auto const folder_count = root.beginReadArray ("SupplementalHistoryFolders");
  for (int index = 0; index < folder_count; ++index)
    {
      root.setArrayIndex (index);
      loaded.supplemental_history_folders.append ({root.value ("Path").toString (),
                                                   root.value ("IncludeSubfolders", false).toBool ()});
    }
  root.endArray ();
  loaded.highlight_only_fields = root.value ("OnlyFieldsSought", false).toBool ();
  loaded.include_WAE_entities = root.value ("IncludeWAEEntities", false).toBool ();
  settings_ = normalize (std::move (loaded));
}

void HistorySettingsStore::save (QSettings& root) const
{
  SettingsGroup g {&root, "Configuration"};
  root.setValue ("HighlightByMode", settings_.highlight_by_mode);
  root.setValue ("AdifLogFile", settings_.adif_log_file);
  root.setValue ("SupplementalHistoryFiles", settings_.supplemental_history_files);
  root.beginWriteArray ("SupplementalHistoryFolders", settings_.supplemental_history_folders.size ());
  for (int index = 0; index < settings_.supplemental_history_folders.size (); ++index)
    {
      root.setArrayIndex (index);
      auto const& folder = settings_.supplemental_history_folders.at (index);
      root.setValue ("Path", folder.path);
      root.setValue ("IncludeSubfolders", folder.include_subfolders);
    }
  root.endArray ();
  root.setValue ("OnlyFieldsSought", settings_.highlight_only_fields);
  root.setValue ("IncludeWAEEntities", settings_.include_WAE_entities);
}

bool HistorySettingsStore::commit (HistorySettings next, std::function<void ()> const& before_notify)
{
  auto normalized = normalize (std::move (next));
  bool const changed = normalized.adif_log_file != settings_.adif_log_file
    || normalized.supplemental_history_files != settings_.supplemental_history_files
    || normalized.supplemental_history_folders != settings_.supplemental_history_folders;
  settings_ = std::move (normalized);
  if (before_notify) before_notify ();
  if (changed) Q_EMIT sources_changed ();
  return changed;
}

QString HistorySettingsStore::adif_log_file_path () const
{
  return resolve_adif_log_path (settings_.adif_log_file, data_dirs_.writeable_data_dir);
}
