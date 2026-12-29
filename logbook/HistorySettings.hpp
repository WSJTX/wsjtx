#ifndef HISTORY_SETTINGS_HPP_
#define HISTORY_SETTINGS_HPP_

#include <functional>

#include <QObject>
#include <QString>
#include <QStringList>

#include "DataDirectories.hpp"
#include "logbook/HistoryFolder.hpp"

class QSettings;

struct HistorySettings final
{
  QString adif_log_file;
  QStringList supplemental_history_files;
  HistoryFolders supplemental_history_folders;
  bool highlight_by_mode {false};
  bool highlight_only_fields {false};
  bool include_WAE_entities {false};
};

QString history_path_key (QString path);
QString resolve_adif_log_path (QString const& custom, QDir const& writeable_data_dir);
QStringList normalize_history_files (QStringList const& files, QString const& primary_path);
HistoryFolders normalize_history_folders (HistoryFolders const& folders);

class HistorySettingsStore final
  : public QObject
{
  Q_OBJECT

public:
  explicit HistorySettingsStore (DataDirectories data_dirs = {}, QObject * parent = nullptr);

  // Loads committed settings for initialization without emitting sources_changed.
  void load (QSettings& root, DataDirectories const& data_dirs);
  void save (QSettings& root) const;

  // Normalizes paths, updates committed settings, invokes before_notify if
  // provided, and emits sources_changed only when an indexed source changed.
  bool commit (HistorySettings next, std::function<void ()> const& before_notify = {});

  DataDirectories const& data_directories () const {return data_dirs_;}
  QDir const& writeable_data_dir () const {return data_dirs_.writeable_data_dir;}
  QDir const& data_dir () const {return data_dirs_.data_dir;}

  HistorySettings const& settings () const {return settings_;}
  QString const& custom_adif_log_file () const {return settings_.adif_log_file;}
  QString adif_log_file_path () const;
  QStringList const& supplemental_history_files () const {return settings_.supplemental_history_files;}
  HistoryFolders const& supplemental_history_folders () const {return settings_.supplemental_history_folders;}
  bool highlight_by_mode () const {return settings_.highlight_by_mode;}
  bool highlight_only_fields () const {return settings_.highlight_only_fields;}
  bool include_WAE_entities () const {return settings_.include_WAE_entities;}

  Q_SIGNAL void sources_changed () const;

private:
  HistorySettings normalize (HistorySettings settings) const;

  DataDirectories data_dirs_;
  HistorySettings settings_;
};

#endif
