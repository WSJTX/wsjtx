#ifndef ALERT_SOUND_SETS_HPP
#define ALERT_SOUND_SETS_HPP

#include <QCoreApplication>
#include <QDir>
#include <QList>
#include <QMap>
#include <QSharedPointer>
#include <QString>

class QTemporaryFile;

struct AlertSoundSet
{
  struct Clip
  {
    QString name;
    QString file;
    QSharedPointer<QTemporaryFile> draft;
  };

  QString name;
  QString id;
  QString base;
  QMap<QString, Clip> clips;
};

class AlertSoundSets
{
  Q_DECLARE_TR_FUNCTIONS (AlertSoundSets)
public:
  void load (QDir const& data, QString const& voice_manifest);
  int selection (QString const& id, int legacy_voice) const;
  int voice (int index) const;
  QString file (int index, QString const& key) const;
  QString assign (int& index, QString const& key, QString const& source);
  QString save (AlertSoundSets const& previous);
  bool installed (int index) const { return index >= 0 && index < installed_count_; }
  QString unique_name (QString const&) const;
  int create (QString const& name, int from = 0);

  QList<AlertSoundSet> sets;
  QString error;

private:
  QDir root_;
  QDir default_sounds_;
  QDir voice_root_;
  int installed_count_ {};
};

#endif
