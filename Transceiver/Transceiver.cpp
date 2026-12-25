#include "Transceiver.hpp"

#include <ostream>
#include <utility>

#include <QEvent>
#include <QPointer>
#include <QVector>

#include "moc_Transceiver.cpp"

Transceiver::Transceiver (logger_type * logger, QObject * parent)
  : QObject {parent}
  , logger_ {logger}
{
  qRegisterMetaType<RigFrequency::Request> ("RigFrequency::Request");
  qRegisterMetaType<RigFrequency::Result> ("RigFrequency::Result");
  qRegisterMetaType<RigFrequency::Evidence> ("RigFrequency::Evidence");
  qRegisterMetaType<ModeStatus> ("Transceiver::ModeStatus");
}

namespace
{
  thread_local int deferred_delete_holds {0};
  thread_local unsigned long long deferred_deletes_held {0};
  thread_local QVector<QPointer<QObject>> held_deletes;
}

Transceiver::DeferredDeleteHold::DeferredDeleteHold ()
{
  ++deferred_delete_holds;
}

Transceiver::DeferredDeleteHold::~DeferredDeleteHold ()
{
  if (--deferred_delete_holds || held_deletes.isEmpty ()) return;
  QVector<QPointer<QObject>> pending;
  pending.swap (held_deletes);

  // Qt 6.7+ coalesces subsequent deleteLater() calls on the original object.
  auto * relay = new QObject;
  QObject::connect (relay, &QObject::destroyed, [pending = std::move (pending)] {
    for (auto const& object : pending)
      {
        if (!object) continue;
        if (deferred_delete_holds)
          {
            held_deletes.append (object);
            ++deferred_deletes_held;
          }
        else delete object.data ();
      }
  });
  relay->deleteLater ();
}

unsigned long long Transceiver::DeferredDeleteHold::held_count ()
{
  return deferred_deletes_held;
}

bool Transceiver::event (QEvent * e)
{
  if (e->type () == QEvent::DeferredDelete && deferred_delete_holds)
    {
      held_deletes.append (this);
      ++deferred_deletes_held;
      return true;
    }
  return QObject::event (e);
}

#if !defined (QT_NO_DEBUG_STREAM)
QDebug operator << (QDebug d, Transceiver::TransceiverState const& s)
{
  d.nospace ()
    << "Transceiver::TransceiverState(online: " << (s.online_ ? "yes" : "no")
    << " Frequency {" << s.rx_frequency_ << "Hz, " << s.tx_frequency_ << "Hz} " << s.mode_
    << "; SPLIT: " << (Transceiver::TransceiverState::Split::on == s.split_ ? "on" : Transceiver::TransceiverState::Split::off == s.split_ ? "off" : "unknown")
    << "; PTT: " << (s.ptt_ ? "on" : "off")
    << "; AUDIO: " << (s.audio_ ? "on" : "off")
    << "; TX_AUDIO: " << (s.tx_audio_ ? "on" : "off")
    << "; TUNE: " << (s.tune_ ? "on" : "off")
    << "; QUICK: " << (s.quick_ ? "on" : "off")
    << "; PERIOD: " << s.period_ << "sec."
    << "; RECEIVE_POLICY: " << int (s.receive_policy_)
    << "; RECEIVE_CONTEXT: " << s.receive_context_
    << "; BLOCKSIZE: " << s.blocksize_
    << "; RX_ANTENNA: " << s.rx_antenna_
    << "; IQ_CENTER: " << s.iq_center_
    << "; IQ_ATTENUATION: " << s.iq_attenuation_
    << "; TX_ANTENNA: " << s.tx_antenna_
    << "; SYMBOLSLENGTH: " << s.tx_request_.symbols_length
    << "; FRAMESPERSYMBOL: " << s.tx_request_.frames_per_symbol
    << "; TRFREQUENCY: " << s.tx_request_.frequency_hz << "Hz"
    << "; TONESPACING: " << s.tx_request_.tone_spacing
    << "; SYNCHRONIZE: " << (s.tx_request_.synchronize ? "on" : "off")
    << "; DBSNR: " << s.tx_request_.snr_db
    << "; TRPERIOD: " << s.tx_request_.tr_period_s << "sec."
    << "; SPREAD: " << s.spread_
    << "; NSYM: " << s.nsym_
    << "; VOLUME: " << s.volume_
    << "; TXVOLUME: " << s.txvolume_
    << "; LEVEL: " << s.level_ << "dBm"
    << "; POWER: " << s.power_ << "mWatts"
    << "; SWR: " << s.swr_
    << "; TUNING_RANGES: " << s.tuning_ranges_.size ()
    << "; TX_SESSION: " << s.tx_request_.session_id.value ()
    << "; TX_GENERATION: " << s.tx_request_.generation.value ()
    << ")\n";
  return d.space (); 
}
#endif

std::ostream& operator << (std::ostream& os, Transceiver::MODE m)
{
  auto const& mo = Transceiver::staticMetaObject;                             \
  return os << mo.enumerator (mo.indexOfEnumerator ("MODE")).valueToKey (static_cast<int> (m)); \
}

std::ostream& operator << (std::ostream& os, Transceiver::TransceiverState const& s)
{
  return os
    << "Transceiver::TransceiverState(online: " << (s.online_ ? "yes" : "no")
    << " Frequency {" << s.rx_frequency_ << "Hz, " << s.tx_frequency_ << "Hz} Mode: " << s.mode_
    << "; SPLIT: " << (Transceiver::TransceiverState::Split::on == s.split_ ? "on" : Transceiver::TransceiverState::Split::off == s.split_ ? "off" : "unknown")
    << "; PTT: " << (s.ptt_ ? "on" : "off")
    << "; POWER: " << s.power_ << "mWatts"
    << "; SWR: " << s.swr_
    << "; TUNE: " << s.tune_
    << "; TX_SESSION: " << s.tx_request_.session_id.value ()
    << "; TX_GENERATION: " << s.tx_request_.generation.value ()
    << ")\n";
}

ENUM_QDATASTREAM_OPS_IMPL (Transceiver, MODE);

ENUM_CONVERSION_OPS_IMPL (Transceiver, MODE);

bool differs_except_meters (Transceiver::TransceiverState const& lhs, Transceiver::TransceiverState const& rhs)
{
  return lhs.online_ != rhs.online_
    || lhs.rx_frequency_ != rhs.rx_frequency_
    || lhs.tx_frequency_ != rhs.tx_frequency_
    || lhs.rx_frequency_command_ != rhs.rx_frequency_command_
    || lhs.tx_frequency_command_ != rhs.tx_frequency_command_
    || lhs.restore_partial_split_ != rhs.restore_partial_split_
    || !RigFrequency::same_operation (lhs.frequency_requests_[0], rhs.frequency_requests_[0])
    || !RigFrequency::same_operation (lhs.frequency_requests_[1], rhs.frequency_requests_[1])
    || lhs.mode_ != rhs.mode_
    || lhs.split_ != rhs.split_
    || lhs.ptt_ != rhs.ptt_
    || lhs.audio_ != rhs.audio_
    || lhs.tx_audio_ != rhs.tx_audio_
    || lhs.tune_ != rhs.tune_
    || lhs.quick_ != rhs.quick_
    || lhs.period_ != rhs.period_
    || lhs.receive_policy_ != rhs.receive_policy_
    || lhs.receive_context_ != rhs.receive_context_
    || lhs.blocksize_ != rhs.blocksize_
    || lhs.rx_antenna_ != rhs.rx_antenna_
    || lhs.iq_center_ != rhs.iq_center_
    || lhs.iq_attenuation_ != rhs.iq_attenuation_
    || lhs.tx_antenna_ != rhs.tx_antenna_
    || lhs.tx_request_ != rhs.tx_request_
    || lhs.spread_ != rhs.spread_
    || lhs.nsym_ != rhs.nsym_
    || lhs.volume_ != rhs.volume_
    || lhs.txvolume_ != rhs.txvolume_
    || lhs.tuning_ranges_ != rhs.tuning_ranges_;
}

bool operator != (Transceiver::TransceiverState const& lhs, Transceiver::TransceiverState const& rhs)
{
  return differs_except_meters (lhs, rhs)
    || lhs.level_ != rhs.level_
    || lhs.power_ != rhs.power_
    || lhs.swr_ != rhs.swr_;
}

bool operator == (Transceiver::TransceiverState const& lhs, Transceiver::TransceiverState const& rhs)
{
  return !(lhs != rhs);
}
