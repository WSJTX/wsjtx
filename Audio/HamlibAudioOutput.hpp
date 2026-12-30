#ifndef HAMLIB_AUDIO_OUTPUT_HPP_
#define HAMLIB_AUDIO_OUTPUT_HPP_

#include <memory>
#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QPointer>
#include "Audio/AudioOutputSink.hpp"
#include "Audio/NetworkAudioTxTiming.hpp"

class HamlibStreamSession;
class QTimer;

class HamlibAudioOutput final : public AudioOutputSink
{
  Q_OBJECT
public:
  explicit HamlibAudioOutput (QObject * parent = nullptr);
  ~HamlibAudioOutput () override;
  int bufferSize () const override;
  int unplayedBufferBytes () const override;
  bool completionIsAsynchronous () const override {return true;}
  bool isIdle () const override {return state_ == State::Stopped || state_ == State::Failed;}

  Q_SLOT void prepareNetworkTx (qint64 id);
  Q_SLOT void cancelNetworkTx (qint64 id) override;
  bool hasPreparedNetworkTx (qint64 id) const override;
  bool activateNetworkTx (qint64 id, QIODevice *, TxEvidence::TxPlaybackContext) override;
  Q_SIGNAL void networkTxPrepared (qint64 id);
  Q_SIGNAL void networkTxPreparationFailed (qint64 id, QString message);
  Q_SIGNAL void networkTxPreparationClosed (qint64 id);

  void cancelPreparation ();

  Q_SLOT void setSession (std::shared_ptr<HamlibStreamSession> session);
  Q_SLOT void setFormat (AudioDeviceInfo const&, unsigned channels,
                         int frames_buffered = 0) override;
  Q_SLOT void restart (QIODevice * source, TxEvidence::TxPlaybackContext,
                       qint64 period_offset_ms = -1) override;
  Q_SLOT void suspend () override;
  Q_SLOT void resume () override;
  Q_SLOT void reset () override;
  Q_SLOT void abortTransmit () override;
  Q_SLOT void stop () override;
  Q_SLOT void setAttenuation (qreal attenuation) override;
  Q_SLOT void resetAttenuation () override;

private:
  friend class TestHamlibAudioOutput;
  enum class State {Stopped, Preparing, Prepared, Feeding, Draining, Tail, Closing, Failed};
  void openStream (QIODevice *, TxEvidence::TxPlaybackContext, qint64 preparationId);
  void beginFeeding ();
  void pump ();
  void pumpBlock ();
  void opened (quint64 generation, int sampleRate, int channels);
  void progress (quint64 generation, qint64 accepted, qint64 pending);
  void drained (quint64 generation);
  void fail (QString const& message);
  void reset (bool preferUnkey);
  void finish (State terminal = State::Stopped, bool preferUnkey = false);
  void closed (quint64 generation);
  void completeClose ();
  void publish (bool startEvent = false) const;
  bool matches (quint64 generation) const;

  std::shared_ptr<HamlibStreamSession> session_;
  QList<QMetaObject::Connection> connections_;
  QPointer<QIODevice> source_;
  QTimer * timer_;
  QElapsedTimer clock_;
  State state_ {State::Stopped};
  State close_terminal_ {State::Stopped};
  bool close_failed_ {false};
  QString close_error_;
  struct PendingStart
  {
    QPointer<QIODevice> source;
    TxEvidence::TxPlaybackContext context;
    qint64 period_offset_ms;
  };
  std::unique_ptr<PendingStart> pending_start_;
  std::shared_ptr<HamlibStreamSession> pending_session_;
  bool session_change_pending_ {false};
  TxEvidence::TxPlaybackContext context_;
  TxEvidence::TxBackendError error_ {TxEvidence::TxBackendError::None};
  quint64 connection_epoch_ {0};
  quint64 generation_ {0};
  qint64 preparation_id_ {0};
  qint64 attempt_ {0};
  quint64 operation_ {0};
  qint64 next_block_ns_ {0};
  int lead_ms_ {0};
  NetworkAudioTxTiming::Clock::time_point tx_epoch_;
  int tailMs () const;
  qint64 deadline_ms_ {0};
  qint64 accepted_bytes_ {0};
  qint64 submitted_bytes_ {0};
  qint64 served_frames_ {0};
  qint64 backend_pending_bytes_ {0};
  QByteArray pending_;
  unsigned channels_ {1};
  double gain_ {1.};
  bool stop_requested_ {false};
};
#endif
