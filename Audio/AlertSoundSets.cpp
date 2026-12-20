#include "AlertSoundSets.hpp"

#include <QAudioFormat>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryFile>
#include <QTextStream>
#include <QUuid>

#include "Audio/BWFFile.hpp"
#include "qt_helpers.hpp"

namespace
{
  QJsonArray personal_sets (AlertSoundSets const& library, QSet<QString>& files)
  {
    QJsonArray result;
    for (int i = 0; i < library.sets.size (); ++i)
      {
        if (library.installed (i)) continue;
        auto const& set = library.sets.at (i);
        QJsonObject clips;
        for (auto it = set.clips.cbegin (); it != set.clips.cend (); ++it)
          {
            clips.insert (it.key (), QJsonObject {{"name", it->name}, {"file", it->file}});
            files.insert (it->file);
          }
        result.append (QJsonObject {{"name", set.name}, {"id", set.id}, {"base", set.base}, {"clips", clips}});
      }
    return result;
  }
}

void AlertSoundSets::load (QDir const& data, QString const& voice_manifest)
{
  root_ = QDir {data.absoluteFilePath ("alert-sounds")};
  default_sounds_ = app_sounds_directory ();
  sets = {{tr ("Default"), {}, {}, {}}};
  QFile manifest {voice_manifest};
  if (!manifest.fileName ().isEmpty () && manifest.open (QIODevice::ReadOnly | QIODevice::Text))
    {
      voice_root_ = QFileInfo {manifest}.absoluteDir ();
      QTextStream stream {&manifest};
      while (!stream.atEnd ())
        {
          QString path, name;
          if (parse_app_voice_entry (stream.readLine (), path, name))
            sets.append ({name, {}, path, {}});
        }
    }
  installed_count_ = sets.size ();

  QFile file {root_.filePath ("sets.json")};
  error.clear ();
  if (!file.exists ()) return;
  if (!file.open (QIODevice::ReadOnly))
    {
      error = file.errorString ();
      return;
    }
  auto const doc = QJsonDocument::fromJson (file.readAll ());
  error = tr ("The saved alert sound sets could not be read from %1.").arg (file.fileName ());
  if (!doc.isArray ()) return;
  static QRegularExpression const managed {R"(\Aclip-[a-zA-Z0-9]+\.wav\z)"};
  QList<AlertSoundSet> personal;
  for (auto const& value : doc.array ())
    {
      auto const obj = value.toObject ();
      AlertSoundSet set {obj["name"].toString (), obj["id"].toString (), obj["base"].toString (), {}};
      if (set.name.isEmpty () || set.id.isEmpty () || !obj["clips"].isObject ()) return;
      auto const clips = obj["clips"].toObject ();
      for (auto it = clips.begin (); it != clips.end (); ++it)
        {
          auto const clip = it.value ().toObject ();
          auto const path = clip["file"].toString ();
          if (!managed.match (path).hasMatch ()) return;
          set.clips.insert (it.key (), {clip["name"].toString (), path, {}});
        }
      personal.append (set);
    }
  sets.append (personal);
  error.clear ();
}

int AlertSoundSets::selection (QString const& id, int legacy_voice) const
{
  for (int i = installed_count_; i < sets.size (); ++i)
    if (sets.at (i).id == id) return i;
  return installed (legacy_voice) ? legacy_voice : 0;
}

int AlertSoundSets::voice (int index) const
{
  if (installed (index)) return index;
  for (int i = 1; i < installed_count_; ++i)
    if (sets.at (i).base == sets.at (index).base) return i;
  return 0;
}

QString AlertSoundSets::file (int index, QString const& key) const
{
  auto const& clips = sets.at (index).clips;
  auto const it = clips.constFind (key);
  if (it != clips.cend ())
    {
      auto const path = root_.filePath (it->file);
      if (QFileInfo {path}.isReadable ()) return path;
    }
  auto const& base = sets.at (voice (index)).base;
  if (!base.isEmpty () && key != "Message.wav")
    {
      auto const path = sounds_subdirectory (voice_root_, base).absoluteFilePath (key);
      if (QFileInfo {path}.isReadable ()) return path;
    }
  return default_sounds_.absoluteFilePath (key);
}

QString AlertSoundSets::unique_name (QString const& name) const
{
  QString candidate = name;
  for (int n = 2; ; ++n)
    {
      bool used = false;
      for (auto const& set : sets)
        if (!set.name.compare (candidate, Qt::CaseInsensitive)) { used = true; break; }
      if (!used) return candidate;
      candidate = tr ("%1 (%2)").arg (name).arg (n);
    }
}

int AlertSoundSets::create (QString const& name, int from)
{
  auto set = sets.at (from);
  set.name = name;
  set.id = QUuid::createUuid ().toString (QUuid::WithoutBraces);
  sets.append (set);
  return sets.size () - 1;
}

QString AlertSoundSets::assign (int& index, QString const& key, QString const& source)
{
  QFile input {source};
  if (!input.open (QIODevice::ReadOnly)) return input.errorString ();
  constexpr int limit = 8 * 1024 * 1024;
  if (input.size () > limit) return tr ("Choose a WAV file no larger than 8 MiB.");
  if (!root_.mkpath (".")) return tr ("Could not create %1.").arg (root_.path ());
  auto copy = QSharedPointer<QTemporaryFile>::create (root_.filePath ("clip-XXXXXX.wav"));
  if (!copy->open ()) return copy->errorString ();
  auto const bytes = input.read (limit + 1);
  if (bytes.size () != input.size () || bytes.size () > limit) return tr ("Could not read the complete WAV file.");
  if (copy->write (bytes) != bytes.size () || !copy->flush ()) return copy->errorString ();
  auto const path = copy->fileName ();
  copy->close ();
  BWFFile wav {QAudioFormat {}, path};
  if (!wav.openStrictPcm ()) return tr ("Choose an uncompressed PCM WAV file with a valid header.");
  auto const& pcm = wav.pcmFormat ();
  if (!pcm.isValid () || pcm.channel_count > 2
      || (pcm.bits_per_sample != 8 && pcm.bits_per_sample != 16)
      || pcm.byte_order != QSysInfo::LittleEndian || wav.size () <= 0 || wav.size () % pcm.bytesPerFrame ())
    return tr ("Choose a mono or stereo WAV file with 8-bit or 16-bit PCM audio.");

  if (wav.size () / pcm.bytesPerFrame () > 10LL * pcm.sample_rate)
    return tr ("Choose a WAV file no longer than 10 seconds.");

  if (installed (index)) index = create (unique_name (tr ("Custom")), index);
  sets[index].clips.insert (key, {QFileInfo {source}.fileName (), QFileInfo {path}.fileName (), copy});
  return {};
}

QString AlertSoundSets::save (AlertSoundSets const& previous)
{
  QSet<QString> old_files, files;
  auto const data = personal_sets (*this, files);
  if (data == personal_sets (previous, old_files)) return {};
  QSaveFile file {root_.filePath ("sets.json")};
  if (!root_.mkpath (".")) return tr ("Could not create %1.").arg (root_.path ());
  if (!file.open (QIODevice::WriteOnly)) return file.errorString ();
  auto const bytes = QJsonDocument {data}.toJson ();
  if (file.write (bytes) != bytes.size () || !file.commit ()) return file.errorString ();

  // Duplicates can share a recording. Retire only files absent from the committed library.
  for (auto& set : sets)
    for (auto& clip : set.clips)
      if (clip.draft)
        {
          clip.draft->setAutoRemove (false);
          clip.draft.clear ();
        }
  for (auto const& path : old_files - files) QFile::remove (root_.filePath (path));
  return {};
}
