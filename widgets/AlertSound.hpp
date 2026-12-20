#ifndef ALERT_SOUND_HPP_
#define ALERT_SOUND_HPP_

#include "Audio/AudioDeviceInfo.hpp"
#include <QFileInfo>
#include <QSoundEffect>
#include <QUrl>
#include <functional>
#include <utility>

inline QSoundEffect * playAlertSound (QString const& file, QObject * owner,
                            AudioDeviceInfo const& device,
                            std::function<void (bool)> accepted = {})
{
  QFileInfo const source {file};
  if (device.isNull () || !source.isFile () || !source.isReadable ())
    {
      if (accepted) accepted (false);
      return nullptr;
    }
  // Use the exact endpoint that passed the TX check, even for the system default.
  auto * effect = new QSoundEffect {device, owner};
  QObject::connect (effect, &QSoundEffect::playingChanged, effect, [effect] {
    if (effect->isPlaying ()) return;
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    // The last WASAPI render client must outlive natural completion to present its queued audio.
    if (auto * parent = effect->parent (); parent && effect->status () == QSoundEffect::Ready) {
      auto const completed = QStringLiteral ("wsjtxCompletedAlertSound");
      if (auto * previous = parent->findChild<QSoundEffect *> (completed, Qt::FindDirectChildrenOnly)) {
        if (previous == effect) return;
        previous->setObjectName (QString {});
        previous->deleteLater ();
      }
      effect->setObjectName (completed);
      return;
    }
#endif
    effect->deleteLater ();
  });
  QObject::connect (effect, &QSoundEffect::statusChanged, effect, [effect] {
    if (effect->status () == QSoundEffect::Error) effect->deleteLater ();
  });
  effect->setSource (QUrl::fromLocalFile (file));
  if (effect->status () != QSoundEffect::Error) effect->play ();
  if (!accepted) return effect;
  auto notify = [effect, completion = std::move (accepted)] () mutable {
    if (!completion || effect->status () == QSoundEffect::Loading) return;
    auto result = std::exchange (completion, {});
    result (effect->status () == QSoundEffect::Ready);
  };
  if (effect->status () == QSoundEffect::Loading)
    QObject::connect (effect, &QSoundEffect::statusChanged, effect, std::move (notify));
  else
    notify ();
  return effect;
}

#endif
