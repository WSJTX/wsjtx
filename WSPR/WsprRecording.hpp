#ifndef WSPR_RECORDING_HPP
#define WSPR_RECORDING_HPP

#include <QString>

class QDir;

// A live WSPR period keeps the save policy it had when reception finished.
class WsprRecording
{
public:
  WsprRecording (QDir const& tempDir, QDir const& saveDir, QString const& timestamp,
                 bool saveAll, bool saveDecoded);

  QString const& baseName () const {return baseName_;}
  bool saveC2 (double dialMHz);
  enum class Result {WriteFailed, NoDecodes, Decoded};
  void finish (Result) const;

private:
  QString baseName_;
  bool saveAll_;
  bool saveDecoded_;
  bool wroteC2_ {false};
};

#endif
