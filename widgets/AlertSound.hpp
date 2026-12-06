#ifndef ALERT_SOUND_HPP_
#define ALERT_SOUND_HPP_

#include <QSoundEffect>
#include <QUrl>

inline void playAlertSound (QString const& file, QObject * owner)
{
  if (file.isEmpty ()) return;
  auto * effect = new QSoundEffect {owner};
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
  effect->play ();
}

#endif
