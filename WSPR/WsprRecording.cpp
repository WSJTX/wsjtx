#include "WsprRecording.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "wsjtx_config.h"

extern "C" int savec2_ (char const *, int *, double *, fortran_charlen_t);

WsprRecording::WsprRecording (QDir const& tempDir, QDir const& saveDir, QString const& timestamp,
                             bool saveAll, bool saveDecoded)
  : baseName_ {(saveAll || saveDecoded ? saveDir : tempDir).absoluteFilePath (timestamp)}
  , saveAll_ {saveAll}
  , saveDecoded_ {saveDecoded}
{
}

bool WsprRecording::saveC2 (double dialMHz)
{
  if (!saveAll_ && !saveDecoded_) return true;
  if (!QDir {}.mkpath (QFileInfo {baseName_}.absolutePath ())) return false;

  auto const name = (baseName_ + ".c2").toLocal8Bit ();
  int seconds = 120;
  wroteC2_ = savec2_ (name.constData (), &seconds, &dialMHz, name.size ()) == 0;
  return wroteC2_;
}

void WsprRecording::finish (Result result) const
{
  if (saveAll_ || (saveDecoded_ && result == Result::Decoded)) return;
  if (result != Result::WriteFailed) QFile::remove (baseName_ + ".wav");
  if (wroteC2_) QFile::remove (baseName_ + ".c2");
}
