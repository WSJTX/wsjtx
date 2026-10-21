#include "Transceiver/HamlibStreamSession.hpp"

#include <utility>

#include "moc_HamlibStreamSession.cpp"

namespace
{
  QString unavailable ()
  {
    return QObject::tr ("Direct Hamlib network audio is unavailable in this build.");
  }
}

HamlibStreamSession::HamlibStreamSession (QObject * parent)
  : QObject {parent}
{
}

HamlibStreamSession::HamlibStreamSession (
  std::unique_ptr<AudioTxBackend> backend, QObject * parent)
  : QObject {parent}
  , audio_tx_backend_ {std::move (backend)}
{
}

HamlibStreamSession::~HamlibStreamSession () = default;

quint64 HamlibStreamSession::requestAudioRx (int, int, int, int)
{
  quint64 generation;
  bool attached;
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    audio_rx_requested_ = true;
    generation = requested_audio_rx_generation_ = ++next_audio_rx_generation_;
    attached = rig_;
  }
  if (attached) Q_EMIT audioRxError (generation, unavailable ());
  return generation;
}

void HamlibStreamSession::suspendAudioRx ()
{
}

void HamlibStreamSession::acknowledgeAudioRxPcm (quint64)
{
}

void HamlibStreamSession::stopAudioRx ()
{
  std::lock_guard<std::mutex> lock {lifecycle_mutex_};
  audio_rx_requested_ = false;
}

void HamlibStreamSession::attach (RIG * rig)
{
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    rig_ = rig;
    if (audio_rx_requested_) generation = requested_audio_rx_generation_;
  }
  if (generation) Q_EMIT audioRxError (generation, unavailable ());
}

void HamlibStreamSession::detach ()
{
  std::lock_guard<std::mutex> lock {lifecycle_mutex_};
  rig_ = nullptr;
}

quint64 HamlibStreamSession::requestAudioTx (int, int, int)
{
  quint64 generation;
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    generation = ++next_audio_tx_generation_;
  }
  Q_EMIT audioTxError (generation, unavailable ());
  Q_EMIT audioTxClosed (generation);
  return generation;
}

qint64 HamlibStreamSession::writeAudioTx (quint64, QByteArray const&)
{
  return -1;
}

bool HamlibStreamSession::drainAudioTx (quint64)
{
  return false;
}

QString HamlibStreamSession::closeAudioTx (quint64)
{
  return {};
}

void HamlibStreamSession::requestAudioTxClose (quint64)
{
}

qint64 HamlibStreamSession::pendingAudioTxBytes (quint64) const
{
  return 0;
}
