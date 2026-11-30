#ifndef ALERT_SOUND_HPP_
#define ALERT_SOUND_HPP_

#include <QSoundEffect>
#include <QUrl>

inline void playAlertSound (QString const& file, QObject * owner)
{
  if (file.isEmpty ()) return;
  auto * effect = new QSoundEffect {owner};
  QObject::connect (effect, &QSoundEffect::playingChanged, effect, [effect] {
    if (!effect->isPlaying ()) effect->deleteLater ();
  });
  QObject::connect (effect, &QSoundEffect::statusChanged, effect, [effect] {
    if (effect->status () == QSoundEffect::Error) effect->deleteLater ();
  });
  effect->setSource (QUrl::fromLocalFile (file));
  effect->play ();
}

#endif
