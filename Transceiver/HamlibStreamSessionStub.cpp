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
  qRegisterMetaType<FailureKind> ("FailureKind");
  qRegisterMetaType<FailureKind> ("HamlibStreamSession::FailureKind");
}

HamlibStreamSession::HamlibStreamSession (
  std::unique_ptr<AudioTxBackend> backend, QObject * parent)
  : QObject {parent}
  , audio_tx_backend_ {std::move (backend)}
{
  qRegisterMetaType<FailureKind> ("FailureKind");
  qRegisterMetaType<FailureKind> ("HamlibStreamSession::FailureKind");
}

HamlibStreamSession::~HamlibStreamSession () = default;

void HamlibStreamSession::invalidate ()
{
  invalid_ = true;
  audio_rx_delivery_requested_ = false;
  resetRxWatchdog ();
}

quint64 HamlibStreamSession::requestAudioRx (int, int, int, int)
{
  quint64 generation;
  bool attached;
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    if (!isValid ()) return 0;
    audio_rx_requested_ = true;
    audio_rx_delivery_requested_ = true;
    resetRxWatchdog ();
    generation = requested_audio_rx_generation_ = ++next_audio_rx_generation_;
    attached = rig_;
  }
  if (attached && isValid ())
    {
      Q_EMIT recoveryFailure (FailureKind::LocalConfiguration, QStringLiteral ("open"),
                              0, generation, 0, unavailable ());
      Q_EMIT audioRxError (generation, unavailable ());
    }
  return generation;
}

void HamlibStreamSession::suspendAudioRx ()
{
  audio_rx_delivery_requested_ = false;
  resetRxWatchdog ();
}

void HamlibStreamSession::acknowledgeAudioRxPcm (quint64)
{
}

void HamlibStreamSession::stopAudioRx ()
{
  std::lock_guard<std::mutex> lock {lifecycle_mutex_};
  audio_rx_requested_ = false;
  audio_rx_delivery_requested_ = false;
  resetRxWatchdog ();
}

void HamlibStreamSession::stopFailedAudioRx (quint64 generation, quint64 lifetime)
{
  std::lock_guard<std::mutex> lock {lifecycle_mutex_};
  if (!acceptsRecoveryFailure (generation, lifetime)) return;
  audio_rx_requested_ = false;
  audio_rx_delivery_requested_ = false;
  resetRxWatchdog ();
}

void HamlibStreamSession::attach (RIG * rig)
{
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    if (!isValid ()) return;
    rig_ = rig;
    if (audio_rx_requested_) generation = requested_audio_rx_generation_;
  }
  if (generation && isValid ())
    {
      Q_EMIT recoveryFailure (FailureKind::LocalConfiguration, QStringLiteral ("open"),
                              0, generation, 0, unavailable ());
      Q_EMIT audioRxError (generation, unavailable ());
    }
}

void HamlibStreamSession::detach ()
{
  std::lock_guard<std::mutex> lock {lifecycle_mutex_};
  rig_ = nullptr;
}

quint64 HamlibStreamSession::requestAudioTx (int, int, int, int)
{
  quint64 generation;
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    if (!isValid ()) return 0;
    generation = ++next_audio_tx_generation_;
  }
  Q_EMIT audioTxError (generation, unavailable ());
  Q_EMIT audioTxClosed (generation);
  return generation;
}

std::chrono::steady_clock::time_point HamlibStreamSession::beginAudioTx (quint64)
{
  return {};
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

bool HamlibStreamSession::audioTxCloseFailed (quint64) const
{
  return false;
}

void HamlibStreamSession::requestAudioTxClose (quint64, bool)
{
}

qint64 HamlibStreamSession::pendingAudioTxBytes (quint64) const
{
  return 0;
}
