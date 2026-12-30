#include "HamlibTransceiver.hpp"

#include "HamlibStreamSession.hpp"
#include "HamlibRigLock.hpp"
#include "HamlibMode.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <tuple>
#include <utility>
#include <QByteArray>
#include <QString>
#include <QStandardPaths>
#include "ApplicationPaths.hpp"
#include <QFile>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QDebug>
#include <QMetaObject>
#include <QThread>
#include <hamlib/rig.h>
#ifndef HAMLIB_PTTPORT
#include <hamlib/port.h>
#endif
#ifndef HAMLIB_STATE
#include <hamlib/rig_state.h>
#endif
#include "HamlibVfoRoleState.hpp"
#include "HamlibIqReceiver.hpp"
#include "Audio/IqStreamRate.hpp"
#include "DecDataMutex.hpp"
#include <QDateTime>
#include <atomic>
#include <memory>
#include "pimpl_impl.hpp"
#include "moc_HamlibTransceiver.cpp"

#if HAVE_HAMLIB_OLD_CACHING
#define HAMLIB_CACHE_ALL CACHE_ALL
#endif

namespace
{
  bool is_k4_network (rig_model_t model)
  {
#if HAVE_HAMLIB_STREAM_API || defined (RIG_MODEL_K4NET)
    // A newer Hamlib DLL can supply K4NET before the build headers do.
    auto const * caps = rig_get_caps (model);
    return caps && caps->macro_name && std::strcmp (caps->macro_name, "RIG_MODEL_K4NET") == 0;
#else
    Q_UNUSED (model);
    return false;
#endif
  }

  int connection_port_type (rig_model_t model)
  {
    auto const type = rig_get_caps_int (model, RIG_CAPS_PORT_TYPE);
#if HAVE_HAMLIB_STREAM_API || defined (RIG_MODEL_K4NET)
    if (RIG_PORT_CUSTOM == type && is_k4_network (model)) return RIG_PORT_NETWORK;
#endif
#if defined (RIG_MODEL_IC7610NET) || defined (RIG_MODEL_IC9700NET) \
  || defined (RIG_MODEL_IC705NET) || defined (RIG_MODEL_IC905NET) \
  || defined (RIG_MODEL_IC7760NET) || defined (RIG_MODEL_IC7300MK2NET)
    if (RIG_PORT_CUSTOM == type)
      {
        // These backends own their sockets but accept host[:port] through
        // rig_pathname. Other custom transports need not be network services.
        switch (model)
          {
#ifdef RIG_MODEL_IC7610NET
          case RIG_MODEL_IC7610NET:
#endif
#ifdef RIG_MODEL_IC9700NET
          case RIG_MODEL_IC9700NET:
#endif
#ifdef RIG_MODEL_IC705NET
          case RIG_MODEL_IC705NET:
#endif
#ifdef RIG_MODEL_IC905NET
          case RIG_MODEL_IC905NET:
#endif
#ifdef RIG_MODEL_IC7760NET
          case RIG_MODEL_IC7760NET:
#endif
#ifdef RIG_MODEL_IC7300MK2NET
          case RIG_MODEL_IC7300MK2NET:
#endif
            return RIG_PORT_NETWORK;
          default: break;
          }
      }
#endif
    return type;
  }

  bool has_network_credentials (rig_model_t model)
  {
    auto const * caps = rig_get_caps (model);
    if (connection_port_type (model) != RIG_PORT_NETWORK
        || !caps || !caps->cfgparams) return false;
    bool username {false};
    bool password {false};
    for (auto param = caps->cfgparams; param->name; ++param)
      {
        username |= std::strcmp (param->name, "net_username") == 0;
        password |= std::strcmp (param->name, "net_password") == 0;
      }
    return username && password;
  }

  std::pair<bool, bool> audio_stream_availability (rig_model_t model)
  {
#if HAVE_HAMLIB_STREAM_API
    auto const * caps = rig_get_caps (model);
    if (model == RIG_MODEL_DUMMY || !caps || !caps->stream_open || !caps->stream_close)
      return {false, false};
    // Proxies discover their stream capabilities only after connecting.
    if (!caps->stream_caps) return {true, true};
    bool rx {false};
    bool tx {false};
    for (auto stream = caps->stream_caps; stream->formats; ++stream)
      {
        rx |= stream->type == RIG_STREAM_TYPE_AUDIO_RX;
        tx |= stream->type == RIG_STREAM_TYPE_AUDIO_TX;
      }
    return {rx, tx};
#else
    Q_UNUSED (model);
    return {false, false};
#endif
  }

  bool is_smartsdr_model (rig_model_t model)
  {
#ifdef RIG_MODEL_SMARTSDR_A
    if (model >= RIG_MODEL_SMARTSDR_A && model <= RIG_MODEL_SMARTSDR_H) return true;
#endif
#ifdef RIG_MODEL_SMARTSDR
    if (model == RIG_MODEL_SMARTSDR) return true;
#endif
#ifdef RIG_MODEL_SMARTSDR_IQ
    if (model == RIG_MODEL_SMARTSDR_IQ) return true;
#endif
    Q_UNUSED (model);
    return false;
  }

  bool radio_iq_availability (rig_model_t model)
  {
#if HAVE_HAMLIB_IQ_API && defined (RIG_MODEL_SMARTSDR_IQ)
    // Radio IQ replaces the sound card and Hamlib audio of the rig, so it is offered only by the
    // model that gives the program a slice of its own. The other SmartSDR models advertise the same
    // stream, but use a slice that already exists, and a saved profile of one of them would
    // otherwise have its audio settings taken over.
    if (model != RIG_MODEL_SMARTSDR_IQ) return false;
    auto const * caps = rig_get_caps (model);
    if (!caps || !caps->stream_open || !caps->stream_close || !caps->stream_caps)
      return false;
    // The receiver opens CF32 at the rate chosen in the IQ window (96 kHz by default, and the
    // fallback), so only a rig that natively offers both qualifies (an Icom network rig
    // offers IQ_RX too, but only as CS16 at 48 kHz).
    for (auto stream = caps->stream_caps; stream->formats; ++stream)
      {
        if (stream->type != RIG_STREAM_TYPE_IQ_RX
            || !(stream->formats & RIG_STREAM_FORMAT_IQ_CF32))
          continue;
        for (auto rate = stream->sample_rates; *rate; ++rate)
          if (IqStreamRate::default_hz == *rate) return true;
      }
    return false;
#else
    Q_UNUSED (model);
    return false;
#endif
  }

  std::shared_ptr<HamlibStreamSession> makeStreamSession ()
  {
    return {
      new HamlibStreamSession,
      [] (HamlibStreamSession * session) {
        if (session->thread () == QThread::currentThread ())
          {
            delete session;
          }
        else
          {
            QMetaObject::invokeMethod (
              session, "deleteLater", Qt::QueuedConnection);
          }
      }};
  }

  int vfo_list (RIG * rig)
  {
    return HAMLIB_STATE (rig)->vfo_list;
  }

  bool has_vfo (RIG * rig, vfo_t vfo)
  {
    return vfo_list (rig) & vfo;
  }

  vfo_t rx_vfo (RIG * rig)
  {
    return has_vfo (rig, RIG_VFO_A) ? RIG_VFO_A : RIG_VFO_MAIN;
  }

  vfo_t tx_vfo (RIG * rig)
  {
    return has_vfo (rig, RIG_VFO_B) ? RIG_VFO_B : RIG_VFO_SUB;
  }

  bool ptt_port_configured (RIG * rig)
  {
    auto ptt_port = HAMLIB_PTTPORT (rig);
    return ptt_port && RIG_PTT_NONE != ptt_port->type.ptt;
  }

  // Unfortunately bandwidth is conflated  with mode, this is probably
  // because Icom do  the same. So we have to  care about bandwidth if
  // we want  to set  mode otherwise we  will end up  setting unwanted
  // bandwidths every time we change mode.  The best we can do via the
  // Hamlib API is to request the  normal option for the mode and hope
  // that an appropriate filter is selected.  Also ensure that mode is
  // only set is absolutely necessary.  On Icoms (and probably others)
  // the filter is  selected by number without checking  the actual BW
  // so unless the  "normal" defaults are set on the  rig we won't get
  // desirable results.
  //
  // As  an ultimate  workaround make  sure  the user  always has  the
  // option to skip mode setting altogether.

  // callback function that receives transceiver capabilities from the
  // hamlib libraries
  int register_callback (rig_model_t rig_model, void * callback_data)
  {
    TransceiverFactory::Transceivers * rigs = reinterpret_cast<TransceiverFactory::Transceivers *> (callback_data);
    // We can't use this one because it is only for testing Hamlib and
    // would confuse users, possibly causing operating on the wrong
    // frequency!
#ifdef RIG_MODEL_DUMMY_NOVFO
    if (RIG_MODEL_DUMMY_NOVFO == rig_model)
      {
        return 1;
      }
#endif

    QString key;
    if (RIG_MODEL_DUMMY == rig_model)
      {
        key = TransceiverFactory::basic_transceiver_name_;
      }
    else
      {
        key = QString::fromLatin1 (rig_get_caps_cptr (rig_model, RIG_CAPS_MFG_NAME_CPTR)).trimmed ()
          + ' '+ QString::fromLatin1 (rig_get_caps_cptr (rig_model, RIG_CAPS_MODEL_NAME_CPTR)).trimmed ()
          // + ' '+ QString::fromLatin1 (rig_get_caps_cptr (rig_model, RIG_CAPS_VERSION)).trimmed ()
          // + " (" + QString::fromLatin1 (rig_get_caps_cptr (rig_model, RIG_CAPS_STATUS)).trimmed () + ')'
          ;
      }

    auto port_type = TransceiverFactory::Capabilities::none;
    switch (connection_port_type (rig_model))
      {
      case RIG_PORT_SERIAL:
        port_type = TransceiverFactory::Capabilities::serial;
        break;

      case RIG_PORT_NETWORK:
        port_type = TransceiverFactory::Capabilities::network;
        break;

      case RIG_PORT_USB:
        port_type = TransceiverFactory::Capabilities::usb;
        break;

      default: break;
      }
    auto const audio = audio_stream_availability (rig_model);
	  auto ptt_type = rig_get_caps_int (rig_model, RIG_CAPS_PTT_TYPE);
    (*rigs)[key] = TransceiverFactory::Capabilities (rig_model
                                                     , port_type
                                                     , RIG_MODEL_DUMMY != rig_model
                                                     && (RIG_PTT_RIG == ptt_type
                                                         || RIG_PTT_RIG_MICDATA == ptt_type)
                                                     , RIG_PTT_RIG_MICDATA == ptt_type
                                                     , false, false
                                                     , has_network_credentials (rig_model)
                                                     , audio.first, audio.second
                                                     , radio_iq_availability (rig_model));
    (*rigs)[key].can_set_split_mode_ =
      rig_get_function_ptr (rig_model, RIG_FUNCTION_SET_SPLIT_FREQ_MODE)
      || rig_get_function_ptr (rig_model, RIG_FUNCTION_SET_SPLIT_MODE)
      || ((rig_get_caps_int (rig_model, RIG_CAPS_TARGETABLE_VFO) & RIG_TARGETABLE_MODE)
          && rig_get_function_ptr (rig_model, RIG_FUNCTION_SET_MODE));

    return 1;			// keep them coming
  }

  int unregister_callback (rig_model_t rig_model, void *)
  {
    rig_unregister (rig_get_caps_int (rig_model, RIG_CAPS_RIG_MODEL));
    return 1;			// keep them coming
  }

  // int frequency_change_callback (RIG * /* rig */, vfo_t vfo, freq_t f, rig_ptr_t arg)
  // {
  //   (void)vfo;			// unused in release build

  //   Q_ASSERT (vfo == RIG_VFO_CURR); // G4WJS: at the time of writing only current VFO is signalled by hamlib

  //   HamlibTransceiver * transceiver (reinterpret_cast<HamlibTransceiver *> (arg));
  //   Q_EMIT transceiver->frequency_change (f, Transceiver::A);
  //   return RIG_OK;
  // }

  class hamlib_tx_vfo_fixup final
  {
  public:
    hamlib_tx_vfo_fixup (RIG * rig, vfo_t tx_vfo)
      : rig_ {rig}
    {
      original_vfo_ = HAMLIB_STATE (rig_)->tx_vfo;
      HAMLIB_STATE (rig_)->tx_vfo = tx_vfo;
    }

    ~hamlib_tx_vfo_fixup ()
    {
      HAMLIB_STATE (rig_)->tx_vfo = original_vfo_;
    }

  private:
    RIG * rig_;
    vfo_t original_vfo_;
  };
}

class HamlibTransceiver::impl final
{
public:
  impl (HamlibTransceiver::logger_type * logger)
    : logger_ {logger}
    , model_ {RIG_MODEL_DUMMY}
    , rig_ {rig_init (model_)}
    , stream_session_ {makeStreamSession ()}
    , ptt_only_ {true}
    , back_ptt_port_ {false}
    , one_VFO_ {false}
    , is_dummy_ {true}
    , freq_query_works_ {true}
    , mode_query_works_ {true}
    , split_query_works_ {true}
    , tickle_hamlib_ {false}
    , get_vfo_works_ {true}
    , set_vfo_works_ {true}
    , do_snr_ {false}
    , do_pwr_ {false}
    , do_swr_ {false}
  {
  }

  impl (HamlibTransceiver::logger_type * logger, unsigned model_number
        , TransceiverFactory::ParameterPack const& params)
    :  logger_ {logger}
    , model_ {model_number}
    , rig_ {rig_init (model_)}
    , stream_session_ {makeStreamSession ()}
    , ptt_only_ {false}
    , managed_recovery_ {params.hamlib_audio_rx || params.hamlib_audio_tx}
    , back_ptt_port_ {TransceiverFactory::TX_audio_source_rear == params.audio_source}
    , one_VFO_ {false}
    , is_dummy_ {RIG_MODEL_DUMMY == model_}
    , freq_query_works_ {rig_ && rig_get_function_ptr (model_, RIG_FUNCTION_GET_FREQ)}
    , mode_query_works_ {rig_ && rig_get_function_ptr (model_, RIG_FUNCTION_GET_MODE)}
    , split_query_works_ {rig_ && rig_get_function_ptr (model_, RIG_FUNCTION_GET_SPLIT_VFO)}
    , tickle_hamlib_ {false}
    , get_vfo_works_ {true}
    , set_vfo_works_ {true}
    , do_snr_ {false}
    , do_pwr_ {false}
    , do_swr_ {false}
  {
  }

  HamlibTransceiver::logger_type& logger () const
  {
    return *logger_;
  }

  void error_check (int ret_code, QString const& doing) const;
  void set_conf (char const * item, char const * value);
  QByteArray get_conf (char const * item);
  Transceiver::MODE map_mode (rmode_t) const;
  rmode_t map_mode (Transceiver::MODE mode) const;
  std::tuple<vfo_t, vfo_t> get_vfos (bool for_split, bool split_ptt_active) const;
  std::tuple<vfo_t, vfo_t> resolve_vfos (bool for_split) const;
  vfo_t rx_command_vfo () const
  {
    return has_vfo (rig_.data (), RIG_VFO_B) ? vfo_roles_.rx_target () : RIG_VFO_MAIN;
  }

  HamlibTransceiver::logger_type mutable * logger_;
  unsigned model_;
  struct RIGDeleter {static void cleanup (RIG *);};
  QScopedPointer<RIG, RIGDeleter> rig_;
  bool rig_open_ {false};
  std::shared_ptr<HamlibStreamSession> stream_session_;

  bool ptt_only_;               // we can use a dummy device for PTT
  bool managed_recovery_ {false};
  bool back_ptt_port_;
  bool one_VFO_;
  bool is_dummy_;

  // these are saved on destruction so we can start new instances
  // where the last one left off
  static freq_t dummy_frequency_;
  static rmode_t dummy_mode_;

  bool const k4_network_ {is_k4_network (model_)};
  HamlibVfoRoleState mutable vfo_roles_ {k4_network_ ? RIG_MODEL_K4 : model_};

  bool freq_query_works_;
  bool mode_query_works_;
  bool split_query_works_;
  bool tickle_hamlib_;          // Hamlib requires a
                                // rig_set_split_vfo() call to
                                // establish the Tx VFO
  bool get_vfo_works_;          // Net rigctl promises what it can't deliver
  bool set_vfo_works_;          // More rigctl promises which it can't deliver
  bool do_snr_;
  bool do_pwr_;
  bool do_swr_;

  // Radio IQ receive (Hamlib stream); declared after rig_ so it is destroyed first.
  std::unique_ptr<HamlibIqReceiver> iq_receiver_;
  std::atomic<bool> iq_gate_ {false};
  qint64 iq_last_retune_ms_ {0};
  int iq_retunes_ {0};
  // the stream rate that could not be opened, so it is not retried on every poll
  int iq_rate_refused_ {0};
  // a rate change left the stream closed (the old rate could not be reopened either)
  bool iq_stopped_ {false};

  static int debug_callback (enum rig_debug_level_e level, rig_ptr_t arg, char const * format, va_list ap);

  // Counts the Hamlib log lines that carry the radio's interlock text, seen as
  // they are logged (rigerror ()'s shared history of about 20 lines can lose
  // them). Needs install_log_callback: Hamlib logs the radio's text at trace
  // level. Counts lines from every thread.
  static std::atomic<unsigned> interlock_lines_;
};

std::atomic<unsigned> HamlibTransceiver::impl::interlock_lines_ {0};
freq_t HamlibTransceiver::impl::dummy_frequency_;
rmode_t HamlibTransceiver::impl::dummy_mode_ {RIG_MODE_NONE};

  // reroute Hamlib diagnostic messages to Qt
int HamlibTransceiver::impl::debug_callback (enum rig_debug_level_e level, rig_ptr_t arg, char const * format, va_list ap)
{
  auto logger = reinterpret_cast<logger_type *> (arg);
  auto message = QString::vasprintf (format, ap);
  va_end (ap);
  if (message.contains ("Interlock", Qt::CaseInsensitive)) ++interlock_lines_;
  auto severity = boost::log::trivial::trace;
  switch (level)
    {
    case RIG_DEBUG_BUG: severity = boost::log::trivial::fatal; break;
    case RIG_DEBUG_ERR: severity = boost::log::trivial::error; break;
    case RIG_DEBUG_WARN: severity = boost::log::trivial::warning; break;
    case RIG_DEBUG_VERBOSE: severity = boost::log::trivial::debug; break;
    case RIG_DEBUG_TRACE: severity = boost::log::trivial::trace; break;
    default: break;
    };
  if (level != RIG_DEBUG_NONE) // no idea what level NONE means so
    // ignore it
    {
      BOOST_LOG_SEV (*logger, severity) << message.trimmed ().toStdString ();
    }
  return 0;
}

void HamlibTransceiver::install_log_callback (logger_type * logger)
{
  rig_set_debug_callback (impl::debug_callback, logger);
  rig_set_debug (RIG_DEBUG_TRACE);
}

void HamlibTransceiver::register_transceivers (logger_type * logger,
                                               TransceiverFactory::Transceivers * registry)
{
  install_log_callback (logger);
  BOOST_LOG_SEV (*logger, boost::log::trivial::info) << "Hamlib version: " << rig_version ();
  rig_load_all_backends ();
  rig_list_foreach_model (register_callback, registry);
}

void HamlibTransceiver::unregister_transceivers ()
{
  rig_list_foreach_model (unregister_callback, nullptr);
}

void HamlibTransceiver::impl::RIGDeleter::cleanup (RIG * rig)
{
  if (rig)
    {
      rig_cleanup (rig);
    }
}

void HamlibTransceiver::impl::error_check (int ret_code, QString const& doing) const
{
  if (RIG_OK != ret_code)
    {
      auto const message = HamlibStreamSession::backendFailureMessage (ret_code, doing);
      if (managed_recovery_)
        {
          Q_EMIT stream_session_->recoveryFailure (
            HamlibStreamSession::backendFailureKind (ret_code),
            doing, ret_code, 0, 0, message);
        }
      CAT_ERROR ("error: " << message.toStdString ());
      throw error {message};
    }
}

std::tuple<vfo_t, vfo_t> HamlibTransceiver::impl::get_vfos (bool for_split, bool split_ptt_active) const
{
  if (get_vfo_works_ && rig_get_function_ptr (model_, RIG_FUNCTION_GET_VFO))
    {
      vfo_t v;
      error_check (hamlibRigCall (rig_.data (), rig_get_vfo, &v), tr ("getting current VFO")); // has side effect of establishing current VFO inside hamlib
      CAT_TRACE ("rig_get_vfo VFO=" << rig_strvfo (v));

      vfo_roles_.observe_active_vfo (v, split_ptt_active);
    }
  else if (!for_split && set_vfo_works_ && rig_get_function_ptr (model_, RIG_FUNCTION_SET_VFO) && rig_get_function_ptr (model_, RIG_FUNCTION_SET_SPLIT_VFO))
    {
      // use VFO A/MAIN for main frequency and B/SUB for Tx
      // frequency if split since these type of radios can only
      // support this way around

      CAT_TRACE ("rig_set_vfo VFO=A/MAIN");
      error_check (hamlibRigCall (rig_.data (), rig_set_vfo, rx_vfo (rig_.data ())), tr ("setting current VFO"));
    }
  // else only toggle available but VFOs should be substitutable 

  return resolve_vfos (for_split);
}

std::tuple<vfo_t, vfo_t> HamlibTransceiver::impl::resolve_vfos (bool for_split) const
{
  auto rx_vfo = ::rx_vfo (rig_.data ());
  auto tx_vfo = (WSJT_RIG_NONE_CAN_SPLIT || !is_dummy_) && for_split
    ? ::tx_vfo (rig_.data ())
    : rx_vfo;
  if (vfo_roles_.reversed ())
    {
      CAT_TRACE ("reversing VFOs");
    }

  auto vfos = vfo_roles_.resolve (rx_vfo, tx_vfo);
  CAT_TRACE ("RX VFO=" << rig_strvfo (std::get<0> (vfos)) << " TX VFO=" << rig_strvfo (std::get<1> (vfos)));
  return vfos;
}

void HamlibTransceiver::impl::set_conf (char const * item, char const * value)
{
  token_t token = rig_token_lookup (rig_.data (), item);
  if (RIG_CONF_END != token)	// only set if valid for rig model
    {
      error_check (rig_set_conf (rig_.data (), token, value), tr ("setting a configuration item"));
    }
}

QByteArray HamlibTransceiver::impl::get_conf (char const * item)
{
  token_t token = rig_token_lookup (rig_.data (), item);
  QByteArray value {128, '\0'};
  if (RIG_CONF_END != token)	// only get if valid for rig model
    {
#if HAVE_HAMLIB_GET_CONF2
      error_check (rig_get_conf2 (rig_.data (), token, value.data (), value.length ()), tr ("getting a configuration item"));
#else
      error_check (rig_get_conf (rig_.data (), token, value.data ()), tr ("getting a configuration item"));
#endif
    }
  return value;
}

HamlibTransceiver::HamlibTransceiver (logger_type * logger,
                                      TransceiverFactory::PTTMethod ptt_type, QString const& ptt_port,
                                      QObject * parent)
  : PollingTransceiver {logger, 0, parent}
  , m_ {logger}
{
  if (!m_->rig_)
    {
      throw error {tr ("Hamlib initialisation error")};
    }
  switch (ptt_type)
    {
    case TransceiverFactory::PTT_method_VOX:
      m_->set_conf ("ptt_type", "None");
      break;

    case TransceiverFactory::PTT_method_CAT:
      // Use the default PTT_TYPE for the rig (defined in the Hamlib
      // rig back-end capabilities).
      break;

    case TransceiverFactory::PTT_method_DTR:
    case TransceiverFactory::PTT_method_RTS:
      if (!ptt_port.isEmpty ())
        {
#if defined (WIN32)
          m_->set_conf ("ptt_pathname", ("\\\\.\\" + ptt_port).toLatin1 ().data ());
#else
          m_->set_conf ("ptt_pathname", ptt_port.toLatin1 ().data ());
#endif
        }

      if (TransceiverFactory::PTT_method_DTR == ptt_type)
        {
          m_->set_conf ("ptt_type", "DTR");
        }
      else
        {
          m_->set_conf ("ptt_type", "RTS");
        }
      m_->set_conf ("ptt_share", "1");
    }

  load_user_settings ();
}

HamlibTransceiver::HamlibTransceiver (logger_type * logger,
                                      unsigned model_number,
                                      TransceiverFactory::ParameterPack const& params,
                                      QObject * parent)
  : PollingTransceiver {logger, params.poll_interval, parent}
  , m_ {logger, model_number, params}
{
  if (!m_->rig_)
    {
      throw error {tr ("Hamlib initialisation error")};
    }
  if (!m_->is_dummy_)
    {
      // printf("Hamlib open params: power_on=%d power_off=%d ptt_share=%d\n",(params.poll_interval & rig__power) == rig__power,(params.poll_interval & rig__power_off) == rig__power_off,(params.poll_interval & ptt__share) == ptt__share);
      if (params.poll_interval & do__pwr) { do_pwr_ = true; do_swr_ = true;}
      if (is_smartsdr_model (model_number)) interlock_refusal_ = true;
      if ((params.poll_interval & iq__audio) == iq__audio)
        {
          interlock_refusal_ = true;
          m_->iq_receiver_.reset (new HamlibIqReceiver {
              [this] (std::vector<ReceiveAudio> blocks) {
                if (!m_->iq_gate_ || dec_data_input_blocked ()) return;
                QMetaObject::invokeMethod (this, [this, blocks = std::move (blocks)] {
                    for (auto const& block : blocks) Q_EMIT receiveAudio (block);
                  }, Qt::QueuedConnection);
              },
              [this] (HamlibIqReceiver::Event event, std::string const& detail) {
                QString text;
                switch (event)
                  {
                  case HamlibIqReceiver::Event::OutOfRange:
                    text = tr ("Radio IQ: the dial frequency is outside the IQ stream, so there is no receive audio");
                    break;
                  case HamlibIqReceiver::Event::NoUtcTime:
                    text = tr ("Radio IQ: the stream has no usable time stamps, so receive periods cannot be aligned");
                    break;
                  case HamlibIqReceiver::Event::StreamStopped:
                    text = tr ("Radio IQ: the stream stopped (%1). Choose another IQ stream rate to open it again")
                      .arg (QString::fromStdString (detail));
                    break;
                  case HamlibIqReceiver::Event::NoData:
                    text = tr ("Radio IQ: no data from the radio for %1, so nothing is received. Check the network")
                      .arg (QString::fromStdString (detail));
                    break;
                  case HamlibIqReceiver::Event::DataResumed:
                    text = tr ("Radio IQ: data from the radio again");
                    break;
                  case HamlibIqReceiver::Event::SamplesLost:
                    text = tr ("Radio IQ: %1 of the stream were lost; the periods under way may be incomplete")
                      .arg (QString::fromStdString (detail));
                    break;
                  }
                LOG_LOG_LOCATION (this->logger (), info, "IQ receive: " << text.toStdString ());
                QMetaObject::invokeMethod (this, [this, text] {
                    Q_EMIT receiveStatus (text);
                  }, Qt::QueuedConnection);
              }});
          qRegisterMetaType<IqSpectrumRow> ("IqSpectrumRow");
          m_->iq_receiver_->setSpectrumSink ([this] (IqSpectrumRow row) {
              QMetaObject::invokeMethod (this, [this, row = std::move (row)] {
                  Q_EMIT iqSpectrum (row);
                }, Qt::QueuedConnection);
            });
        }

      switch (connection_port_type (m_->model_))
        {
        case RIG_PORT_SERIAL:
          if (!params.serial_port.isEmpty ())
            {
              m_->set_conf ("rig_pathname", params.serial_port.toLatin1 ().data ());
            }
          m_->set_conf ("serial_speed", QByteArray::number (params.baud).data ());
          if (params.data_bits != TransceiverFactory::default_data_bits)
            {
              m_->set_conf ("data_bits", TransceiverFactory::seven_data_bits == params.data_bits ? "7" : "8");
            }
          if (params.stop_bits != TransceiverFactory::default_stop_bits)
            {
              m_->set_conf ("stop_bits", TransceiverFactory::one_stop_bit == params.stop_bits ? "1" : "2");
            }

          switch (params.handshake)
            {
            case TransceiverFactory::handshake_none: m_->set_conf ("serial_handshake", "None"); break;
            case TransceiverFactory::handshake_XonXoff: m_->set_conf ("serial_handshake", "XONXOFF"); break;
            case TransceiverFactory::handshake_hardware: m_->set_conf ("serial_handshake", "Hardware"); break;
            default: break;
            }

          if (params.force_dtr)
            {
              m_->set_conf ("dtr_state", params.dtr_high ? "ON" : "OFF");
            }
          if (params.force_rts)
            {
              if (TransceiverFactory::handshake_hardware != params.handshake)
                {
                  m_->set_conf ("rts_state", params.rts_high ? "ON" : "OFF");
                }
            }
          break;

        case RIG_PORT_NETWORK:
          if (!params.network_port.isEmpty ())
            {
              m_->set_conf ("rig_pathname", params.network_port.toLatin1 ().data ());
            }
          break;

        case RIG_PORT_USB:
          if (!params.usb_port.isEmpty ())
            {
              m_->set_conf ("rig_pathname", params.usb_port.toLatin1 ().data ());
            }
          break;

        default:
          throw error {tr ("Unsupported CAT type")};
          break;
        }
    }

  switch (params.ptt_type)
    {
    case TransceiverFactory::PTT_method_VOX:
      m_->set_conf ("ptt_type", "None");
      break;

    case TransceiverFactory::PTT_method_CAT:
      // Use the default PTT_TYPE for the rig (defined in the Hamlib
      // rig back-end capabilities).
      break;

    case TransceiverFactory::PTT_method_DTR:
    case TransceiverFactory::PTT_method_RTS:
      if (params.ptt_port.size ()
          && params.ptt_port != "None"
          && (m_->is_dummy_
              || RIG_PORT_SERIAL != rig_get_caps_int (m_->model_, RIG_CAPS_PORT_TYPE)
              || params.ptt_port != params.serial_port))
        {
#if defined (WIN32)
          m_->set_conf ("ptt_pathname", ("\\\\.\\" + params.ptt_port).toLatin1 ().data ());
#else
          m_->set_conf ("ptt_pathname", params.ptt_port.toLatin1 ().data ());
#endif
        }

      if (TransceiverFactory::PTT_method_DTR == params.ptt_type)
        {
          m_->set_conf ("ptt_type", "DTR");
        }
      else
        {
          m_->set_conf ("ptt_type", "RTS");
        }
      m_->set_conf ("ptt_share", "1");
    }

  // Make Icom CAT split commands less glitchy
  m_->set_conf ("no_xchg", "1");

  load_user_settings ();
  if (has_network_credentials (m_->model_)
      && (!params.network_username.isEmpty () || !params.network_password.isEmpty ()))
    {
      if (params.network_port.trimmed ().isEmpty ())
        {
          throw error {tr ("Set the network server in Settings > Radio before supplying network credentials.")};
        }
      // Login fields belong to the selected server, even when legacy settings name another server.
      m_->set_conf ("rig_pathname", params.network_port.toLatin1 ().constData ());
      m_->set_conf ("net_username", params.network_username.toUtf8 ().constData ());
      m_->set_conf ("net_password", params.network_password.toUtf8 ().constData ());
    }

  if (m_->managed_recovery_) m_->set_conf ("net_auto_reconnect", "0");

#if !HAVE_HAMLIB_STREAM_API
  if (params.hamlib_audio_rx || params.hamlib_audio_tx)
      throw error {tr ("Hamlib network audio is unavailable in this build")};
#else
    {
      if (params.hamlib_audio_tx && m_->k4_network_)
        {
          auto const ptt = HAMLIB_PTTPORT (m_->rig_.data ());
          if (params.ptt_type != TransceiverFactory::PTT_method_CAT || !ptt
              || (ptt->type.ptt != RIG_PTT_RIG && ptt->type.ptt != RIG_PTT_RIG_MICDATA))
            throw error {tr ("K4 network TX audio requires CAT PTT. Select CAT in Settings > Radio and check the ptt_type override in hamlib_settings.json.")};
        }
      auto const token = rig_token_lookup (m_->rig_.data (), "net_tx_enable");
      if (RIG_CONF_END != token)
        {
          m_->error_check (rig_set_conf (m_->rig_.data (), token, params.hamlib_audio_tx ? "1" : "0"),
                           tr ("configuring Hamlib network TX audio"));
          if (params.hamlib_audio_tx)
            {
              m_->set_conf ("net_tx_frame_ms", "20");
              m_->set_conf ("net_tx_latency", "100");
            }
        }
    }
#endif

  // would be nice to get events but not supported on Windows and also not on a lot of rigs
  // rig_set_freq_callback (m_->rig_.data (), &frequency_change_callback, this);
}

HamlibTransceiver::~HamlibTransceiver ()
{
  m_->stream_session_->detach ();
}

std::shared_ptr<HamlibStreamSession> HamlibTransceiver::streamSession () const
{
  return m_->stream_session_;
}

void HamlibTransceiver::load_user_settings ()
{
  //
  // user defined Hamlib settings
  //
  auto settings_file_name = ApplicationPaths::configurationFile (QStandardPaths::AppConfigLocation
                                                    , "hamlib_settings.json");
  if (!settings_file_name.isEmpty ())
    {
      QFile settings_file {settings_file_name};
      qDebug () << "Using Hamlib settings file:" << settings_file_name;
      if (settings_file.open (QFile::ReadOnly))
        {
          QJsonParseError status;
          auto settings_doc = QJsonDocument::fromJson (settings_file.readAll (), &status);
          if (status.error)
            {
              throw error {tr ("Hamlib settings file error: %1 at character offset %2")
                             .arg (status.errorString ()).arg (status.offset)};
            }
          if (!settings_doc.isObject ())
            {
              throw error {tr ("Hamlib settings file error: top level must be a JSON object")};
            }
          auto const& settings = settings_doc.object ();

          //
          // configuration settings
          //
          auto const& config = settings["config"];
          if (!config.isUndefined ())
            {
              if (!config.isObject ())
                {
                  throw error {tr ("Hamlib settings file error: config must be a JSON object")};
                }
              auto const& config_list = config.toObject ();
              for (auto item = config_list.constBegin (); item != config_list.constEnd (); ++item)
                {
                  m_->set_conf (item.key ().toLocal8Bit ().constData ()
                                , (*item).toVariant ().toString ().toLocal8Bit ().constData ());
                }
            }
        }
    }
}

int HamlibTransceiver::do_start ()
{
  frequency_refused_ = false;
  if (!m_->stream_session_->isValid ()) throw error {tr ("Rig connection was cancelled")};
  CAT_TRACE ("starting: " << rig_get_caps_cptr (m_->model_, RIG_CAPS_MFG_NAME_CPTR)
             << ": " << rig_get_caps_cptr (m_->model_, RIG_CAPS_MODEL_NAME_CPTR));

  token_t token = rig_token_lookup (m_->rig_.data (), "client");
  if (RIG_CONF_END != token)	// only set if valid for rig model
    {
      rig_set_conf (m_->rig_.data (), token, "WSJTX");
    }

  m_->error_check (rig_open (m_->rig_.data ()), tr ("opening connection to rig"));
  m_->rig_open_ = true;
  ptt_on_ = false;              // a new connection has keyed nothing
  if (!m_->stream_session_->isValid ()) throw error {tr ("Rig connection was cancelled")};
  if (m_->managed_recovery_) do_ptt (false);

  // A rig receives wherever it transmits, so the transmit ranges are added.
  // Hamlib (4.7.2 in our builds) swaps the second caps lists in when the first
  // receive list is empty, so for backends that fill only the second lists
  // rx_range_list holds the transmit bands alone. The "None" rig controls no
  // radio, so it reports no ranges.
  RigFrequency::Ranges tuning_ranges;
  if (RIG_MODEL_DUMMY != m_->rig_.data ()->caps->rig_model)
    {
      auto const * rig_state = HAMLIB_STATE (m_->rig_.data ());
      for (auto const * range_list : {rig_state->rx_range_list, rig_state->tx_range_list})
        {
          for (int i = 0; i < HAMLIB_FRQRANGESIZ && !RIG_IS_FRNG_END (range_list[i]); ++i)
            {
              if (range_list[i].startf >= 0 && range_list[i].endf >= range_list[i].startf)
                tuning_ranges.push_back ({static_cast<Frequency> (std::llround (range_list[i].startf)),
                                          static_cast<Frequency> (std::llround (range_list[i].endf))});
            }
        }
    }
  update_tuning_ranges (tuning_ranges);

  // reset dynamic state
  m_->one_VFO_ = false;
  m_->vfo_roles_.reset ();
  m_->freq_query_works_ = rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_FREQ);
  m_->mode_query_works_ = rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_MODE);
  m_->split_query_works_ = rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_SPLIT_VFO);
  m_->tickle_hamlib_ = false;
  m_->get_vfo_works_ = true;
  m_->set_vfo_works_ = true;
  do_pwr_ &= (!m_->is_dummy_ && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_LEVEL) && (rig_get_caps_int (m_->model_, RIG_CAPS_HAS_GET_LEVEL) & RIG_LEVEL_RFPOWER_METER_WATTS) == RIG_LEVEL_RFPOWER_METER_WATTS);
  do_swr_ &= (!m_->is_dummy_ && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_LEVEL) && (rig_get_caps_int (m_->model_, RIG_CAPS_HAS_GET_LEVEL) & RIG_LEVEL_SWR) == RIG_LEVEL_SWR);

  // the Net rigctl back end promises all functions work but we must
  // test get_vfo as it determines our strategy for Icom rigs
  vfo_t vfo;
  int rc = rig_get_vfo (m_->rig_.data (), &vfo);
  if (-RIG_ENAVAIL == rc || -RIG_ENIMPL == rc)
    {
      m_->get_vfo_works_ = false;
      // determine if the rig uses single VFO addressing i.e. A/B and
      // no get_vfo function
      if (has_vfo (m_->rig_.data (), RIG_VFO_B))
        {
          m_->one_VFO_ = true;
        }
    }
  else
    {
      m_->error_check (rc, "testing getting current VFO");
    }

  if ((WSJT_RIG_NONE_CAN_SPLIT || !m_->is_dummy_)
      && rig_get_function_ptr (m_->model_, RIG_FUNCTION_SET_SPLIT_VFO)) // if split is possible do some extra setup
    {
      freq_t f1;
      freq_t f2;
      rmode_t m {RIG_MODE_USB};
      rmode_t mb;
      pbwidth_t w {RIG_PASSBAND_NORMAL};
      pbwidth_t wb;
      if (m_->freq_query_works_ && m_->mode_query_works_
          && (!m_->get_vfo_works_ || !rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_VFO)))
        {
          // Icom have deficient CAT protocol with no way of reading which
          // VFO is selected or if SPLIT is selected so we have to simply
          // assume it is as when we started by setting at open time right
          // here. We also gather/set other initial state.
          m_->error_check (rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &f1), tr ("getting current frequency"));
          f1 = std::round (f1);
          CAT_TRACE ("current frequency=" << f1);

          m_->error_check (rig_get_mode (m_->rig_.data (), RIG_VFO_CURR, &m, &w), tr ("getting current mode"));
          CAT_TRACE ("current mode=" << rig_strrmode (m) << " bw=" << w);

          if (!rig_get_function_ptr (m_->model_, RIG_FUNCTION_SET_VFO))
            {
              CAT_TRACE ("rig_vfo_op TOGGLE");
              rc = rig_vfo_op (m_->rig_.data (), RIG_VFO_CURR, RIG_OP_TOGGLE);
            }
          else
            {
              CAT_TRACE ("rig_set_vfo to other VFO");
              rc = rig_set_vfo (m_->rig_.data (), tx_vfo (m_->rig_.data ()));
              if (-RIG_ENAVAIL == rc || -RIG_ENIMPL == rc)
                {
                  // if we are talking to netrigctl then toggle VFO op
                  // may still work
                  CAT_TRACE ("rig_vfo_op TOGGLE");
                  rc = rig_vfo_op (m_->rig_.data (), RIG_VFO_CURR, RIG_OP_TOGGLE);
                }
            }
          if (-RIG_ENAVAIL == rc || -RIG_ENIMPL == rc)
            {
              // we are probably dealing with rigctld so we do not
              // have completely accurate rig capabilities
              m_->set_vfo_works_ = false;
              m_->one_VFO_ = false; // we do not need single VFO addressing
            }
          else
            {
              m_->error_check (rc, tr ("exchanging VFOs"));
            }

          if (m_->set_vfo_works_)
            {
              // without the above we cannot proceed but we know we
              // are on VFO A and that will not change so there's no
              // need to execute this block
              m_->error_check (rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &f2), tr ("getting other VFO frequency"));
              f2 = std::round (f2);
              CAT_TRACE ("rig_get_freq other frequency=" << f2);

              m_->error_check (rig_get_mode (m_->rig_.data (), RIG_VFO_CURR, &mb, &wb), tr ("getting other VFO mode"));
              CAT_TRACE ("rig_get_mode other mode=" << rig_strrmode (mb) << " bw=" << wb);

              update_other_frequency (f2);

              if (!rig_get_function_ptr (m_->model_, RIG_FUNCTION_SET_VFO))
                {
                  CAT_TRACE ("rig_vfo_op TOGGLE");
                  m_->error_check (rig_vfo_op (m_->rig_.data (), RIG_VFO_CURR, RIG_OP_TOGGLE), tr ("exchanging VFOs"));
                }
              else
                {
                  CAT_TRACE ("rig_set_vfo A/MAIN");
                  m_->error_check (rig_set_vfo (m_->rig_.data (), rx_vfo (m_->rig_.data ())), tr ("setting current VFO"));
                }

              if (f1 != f2 || m != mb || w != wb)	// we must have started with MAIN/A
                {
                  update_rx_frequency (f1);
                }
              else
                {
                  m_->error_check (rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &f1), tr ("getting frequency"));
                  f1 = std::round (f1);
                  CAT_TRACE ("rig_get_freq frequency=" << f1);

                  m_->error_check (rig_get_mode (m_->rig_.data (), RIG_VFO_CURR, &m, &w), tr ("getting mode"));
                  CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (m) << " bw=" << w);

                  update_rx_frequency (f1);
                }
            }

          // TRACE_CAT ("rig_set_split_vfo split off");
          // m_->error_check (rig_set_split_vfo (m_->rig_.data (), RIG_VFO_CURR, RIG_SPLIT_OFF, RIG_VFO_CURR), tr ("setting split off"));
          // update_split (false);
        }
      else
        {
          vfo_t v {RIG_VFO_A};  // assume RX always on VFO A/MAIN

          if (m_->get_vfo_works_ && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_VFO))
            {
              m_->error_check (rig_get_vfo (m_->rig_.data (), &v), tr ("getting current VFO")); // has side effect of establishing current VFO inside hamlib
              CAT_TRACE ("rig_get_vfo current VFO=" << rig_strvfo (v));
            }

          m_->vfo_roles_.observe_active_vfo (v, false);

          if (m_->mode_query_works_ && !(rig_get_caps_int (m_->model_, RIG_CAPS_TARGETABLE_VFO) & RIG_TARGETABLE_MODE))
            {
              if (RIG_OK == rig_get_mode (m_->rig_.data (), m_->vfo_roles_.rx_target (), &m, &w))
                {
                  CAT_TRACE ("rig_get_mode current mode=" << rig_strrmode (m) << " bw=" << w);
                }
              else
                {
                  m_->mode_query_works_ = false;
                  // Some rigs (HDSDR) don't have a working way of
                  // reporting MODE so we give up on mode queries -
                  // sets will still cause an error
                  CAT_TRACE ("rig_get_mode can't do on this rig");
                }
            }
        }
      update_mode (HamlibMode::from_hamlib (m));
    }

  m_->tickle_hamlib_ = true;

  if (m_->is_dummy_ && !m_->ptt_only_ && impl::dummy_frequency_)
    {
      // return to where last dummy instance was
      // TODO: this is going to break down if multiple dummy rigs are used
      rig_set_freq (m_->rig_.data (), RIG_VFO_CURR, impl::dummy_frequency_);
      update_rx_frequency (impl::dummy_frequency_);
      if (RIG_MODE_NONE != impl::dummy_mode_)
        {
          rig_set_mode (m_->rig_.data (), RIG_VFO_CURR, impl::dummy_mode_, RIG_PASSBAND_NOCHANGE);
          update_mode (HamlibMode::from_hamlib (impl::dummy_mode_));
        }
    }

#if HAVE_HAMLIB_CACHING || HAVE_HAMLIB_OLD_CACHING
  // we must disable Hamlib caching because it lies about frequency
  // for less than 1 Hz resolution rigs
  auto orig_cache_timeout = rig_get_cache_timeout_ms (m_->rig_.data (), HAMLIB_CACHE_ALL);
  rig_set_cache_timeout_ms (m_->rig_.data (), HAMLIB_CACHE_ALL, 0);
#endif

  int resolution {0};
  if (m_->freq_query_works_)
    {
      freq_t current_frequency;
      m_->error_check (rig_get_freq (m_->rig_.data (), m_->vfo_roles_.rx_target (), &current_frequency), tr ("getting current VFO frequency"));
      current_frequency = std::round (current_frequency);
      Frequency f = current_frequency;
      // K4 CAT tunes in 1 Hz steps. Avoid probing a potentially active Tx VFO on open.
      if (m_->model_ != RIG_MODEL_K4 && !m_->k4_network_ && f && !(f % 10))
        {
          auto test_frequency = f - f % 100 + 55;
          m_->error_check (rig_set_freq (m_->rig_.data (), RIG_VFO_CURR, test_frequency), tr ("setting frequency"));
          freq_t new_frequency;
          m_->error_check (rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &new_frequency), tr ("getting current VFO frequency"));
          new_frequency = std::round (new_frequency);
          switch (static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
            {
            case -5: resolution = -1; break;  // 10Hz truncated
            case 5: resolution = 1; break;    // 10Hz rounded
            case -15: resolution = -2; break; // 20Hz truncated
            case -55: resolution = -3; break; // 100Hz truncated
            case 45: resolution = 3; break;   // 100Hz rounded
            }
          if (1 == resolution)      // may be 20Hz rounded
            {
              test_frequency = f - f % 100 + 51;
              m_->error_check (rig_set_freq (m_->rig_.data (), RIG_VFO_CURR, test_frequency), tr ("setting frequency"));
              m_->error_check (rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &new_frequency), tr ("getting current VFO frequency"));
              if (9 == static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
                {
                  resolution = 2;   // 20Hz rounded
                }
            }
          m_->error_check (rig_set_freq (m_->rig_.data (), RIG_VFO_CURR, current_frequency), tr ("setting frequency"));
        }
    }
  else
    {
      resolution = -1;          // best guess
    }

#if HAVE_HAMLIB_CACHING || HAVE_HAMLIB_OLD_CACHING
  // revert Hamlib cache timeout
  rig_set_cache_timeout_ms (m_->rig_.data (), HAMLIB_CACHE_ALL, orig_cache_timeout);
#endif

  do_poll ();

  if (!m_->stream_session_->isValid ()) throw error {tr ("Rig connection was cancelled")};
  m_->stream_session_->attach (m_->rig_.data ());
  if (m_->iq_receiver_)
    {
      m_->iq_stopped_ = false;
      std::string why;
      int const rate = IqStreamRate::requested ().load ();
      // a saved rate whose stream cannot be opened must not keep CAT from starting: fall back to the default
      m_->iq_receiver_->start (m_->rig_.data (), rate, &why);
      std::string const first_why = why;
      if (!m_->iq_receiver_->running ()
          && (rate == IqStreamRate::default_hz
              || !m_->iq_receiver_->start (m_->rig_.data (), IqStreamRate::default_hz, &why)))
        {
          throw error {rate == IqStreamRate::default_hz
                       ? tr ("Radio IQ receive: %1").arg (QString::fromStdString (why))
                       : tr ("Radio IQ receive: %1 (at %2 kHz: %3)").arg (QString::fromStdString (why))
                           .arg (rate / 1000).arg (QString::fromStdString (first_why))};
        }
      if (m_->iq_receiver_->rateHz () != rate)
        {
          m_->iq_rate_refused_ = rate;
          Q_EMIT receiveStatus (tr ("Radio IQ at %1 kHz: %2; using %3 kHz")
                                .arg (rate / 1000).arg (QString::fromStdString (first_why))
                                .arg (IqStreamRate::default_hz / 1000));
        }
      m_->iq_receiver_->setDialHz (static_cast<double> (state ().frequency ()));
    }

  CAT_TRACE ("finished start " << state () << " reversed=" << m_->vfo_roles_.reversed () << " resolution=" << resolution);
  return resolution;
}

void HamlibTransceiver::do_stop ()
{
  m_->iq_stopped_ = false;
  m_->stream_session_->detach ();
  if (m_->rig_open_ && m_->is_dummy_ && !m_->ptt_only_)
    {
      freq_t frequency;
      if (RIG_OK == rig_get_freq (m_->rig_.data (), RIG_VFO_CURR, &frequency))
        impl::dummy_frequency_ = std::round (frequency);
      if (m_->mode_query_works_)
        {
          rmode_t mode;
          pbwidth_t width;
          if (RIG_OK == rig_get_mode (m_->rig_.data (), RIG_VFO_CURR, &mode, &width))
            impl::dummy_mode_ = mode;
        }
    }
  if (m_->iq_receiver_) m_->iq_receiver_->stop ();
  if (m_->rig_)
    {
      rig_close (m_->rig_.data ());
      m_->rig_open_ = false;
    }

  CAT_TRACE ("state: " << state () << " reversed=" << m_->vfo_roles_.reversed ());
}

bool HamlibTransceiver::mode_readback_expected () const
{
  return m_->mode_query_works_;
}

bool HamlibTransceiver::frequency_readback_expected (RigFrequency::Path path, Frequency target) const
{
  if (!m_->freq_query_works_) return false;
  if (path == RigFrequency::Path::Rx) return !state ().ptt () || !state ().split ();
  return target && (WSJT_RIG_NONE_CAN_SPLIT || !m_->is_dummy_) && !m_->one_VFO_
    && (rig_get_caps_int (m_->model_, RIG_CAPS_TARGETABLE_VFO) & RIG_TARGETABLE_FREQ);
}

double HamlibTransceiver::iq_dial_hz () const
{
  return m_->iq_receiver_ ? m_->iq_receiver_->dialHz () : 0.0;
}

void HamlibTransceiver::do_audio (bool on)
{
  if (!m_->iq_receiver_) return;
  if (on) m_->iq_receiver_->restartPeriod ();
  m_->iq_gate_ = on;
}

void HamlibTransceiver::do_period (double period)
{
  if (m_->iq_receiver_) m_->iq_receiver_->setPeriod (period);
}

void HamlibTransceiver::do_rx_antenna (int antenna)
{
  // Only for a radio IQ slice, which the radio creates on its default antenna.
  if (!m_->iq_receiver_ || antenna < 1 || antenna > 6) return;
  vfo_t const vfo = has_vfo (m_->rig_.data (), RIG_VFO_B) ? RIG_VFO_CURR : RIG_VFO_MAIN;
  value_t option;
  std::memset (&option, 0, sizeof option);
  int const rc = hamlibRigCall (m_->rig_.data (), rig_set_ant, vfo, static_cast<ant_t> (RIG_ANT_1 << (antenna - 1)), option);
  CAT_TRACE ("IQ receive antenna " << antenna << " rc " << rc);
}

bool HamlibTransceiver::do_iq_center (double hz)
{
  // A Hamlib without the token (or a rig without radio IQ) has nothing to hold the center with,
  // so there is nothing to retry.
  auto const token = rig_token_lookup (m_->rig_.data (), "iq_center");
  if (!m_->iq_receiver_ || RIG_CONF_END == token) return true;
  char value[32];
  std::snprintf (value, sizeof value, "%.0f", hz);
  int const rc = hamlibRigCall (m_->rig_.data (), rig_set_conf, token, value);
  CAT_TRACE ("IQ center " << value << " Hz rc " << rc);
  return RIG_OK == rc;
}

void HamlibTransceiver::do_iq_attenuation (int db)
{
  // applied to the next block of the stream, from any thread
  if (m_->iq_receiver_) m_->iq_receiver_->setGainDb (-static_cast<double> (std::clamp (db, 0, 90)));
}

void HamlibTransceiver::do_tx_antenna (int antenna)
{
  // Only an explicit RIG_VFO_TX request sets the transmit antenna; Hamlib checks the port against
  // the list the slice that keys reports.
  if (!m_->iq_receiver_ || antenna < 1 || antenna > 6) return;
  value_t option;
  std::memset (&option, 0, sizeof option);
  int const rc = hamlibRigCall (m_->rig_.data (), rig_set_ant, RIG_VFO_TX, static_cast<ant_t> (RIG_ANT_1 << (antenna - 1)), option);
  CAT_TRACE ("IQ transmit antenna " << antenna << " rc " << rc);
  if (rc != RIG_OK)
    {
      static char const * const names[] {"ANT1", "ANT2", "RX A", "XVTR A", "RX B", "XVTR B"};
      Q_EMIT receiveStatus (tr ("The radio did not accept transmit antenna %1").arg (names[antenna - 1]));
    }
}

void HamlibTransceiver::do_blocksize (qint32 frames)
{
  if (m_->iq_receiver_) m_->iq_receiver_->setBlockFrames (frames);
}

void HamlibTransceiver::do_frequency (Frequency f, MODE m, bool no_ignore)
{
  if (!m_->stream_session_->isValid ()) return;
  if (m_->iq_receiver_) m_->iq_receiver_->setDialHz (static_cast<double> (f));
  CAT_TRACE ("f: " << f << " mode: " << m << " reversed: " << m_->vfo_roles_.reversed ());

  // only change when receiving or simplex or direct VFO addressing
  // unavailable or forced
  if (!state ().ptt () || !state ().split () || !m_->one_VFO_ || no_ignore)
    {
      vfo_t tx_mode_vfo = RIG_VFO_NONE;
      if (state ().split () && m_->mode_query_works_ && UNK != m)
        {
          // During split TX the active VFO can be TX; retain the established roles.
          auto const vfos = state ().ptt ()
            ? m_->resolve_vfos (true)
            : m_->get_vfos (true, false);
          tx_mode_vfo = std::get<1> (vfos);
        }
      auto const target_vfo = m_->rx_command_vfo ();
      auto const still_on = state ().frequency ();
      auto const rc = hamlibRigCall (m_->rig_.data (), rig_set_freq, target_vfo, f);
      // The radio answered, so the connection is alive. Closing the rig would only have the same
      // frequency restored and refused again. A radio that refuses the frequency it is on has
      // another fault. The poll can set the current dial again, which does not end the refusal.
      // A protocol error is an answer only from a radio IQ rig; from others it can be a garbled reply.
      bool const refused = (-RIG_ERJCTED == rc || -RIG_EINVAL == rc || (interlock_refusal_ && -RIG_EPROTO == rc))
        && !state ().ptt () && still_on && still_on != f && refuse_frequency (RigFrequency::Path::Rx);
      if (applying_frequency_request (RigFrequency::Path::Rx)) frequency_refused_ = refused;
      if (refused)
        {
          if (m_->iq_receiver_) m_->iq_receiver_->setDialHz (static_cast<double> (still_on));
          return;
        }
      m_->error_check (rc, tr ("setting frequency"));
      update_rx_frequency (f);

      if (m_->mode_query_works_ && UNK != m)
        {
          rmode_t current_mode;
          pbwidth_t current_width;
          auto new_mode = HamlibMode::to_hamlib (m);
          // The Rx VFO may want its own mode; see do_mode ().
          auto const rx_m = commanded_rx_mode () == UNK ? m : commanded_rx_mode ();
          auto const new_rx_mode = HamlibMode::to_hamlib (rx_m);
          m_->error_check (hamlibRigCall (m_->rig_.data (), HamlibMode::get_uncached_mode, target_vfo, &current_mode, &current_width), tr ("getting current VFO mode"));
          CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (current_mode) << " bw=" << current_width);

          if (HamlibMode::change_required (rx_m, current_mode))
            {
              CAT_TRACE ("rig_set_mode mode=" << rig_strrmode (new_rx_mode));
              m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, target_vfo, new_rx_mode, RIG_PASSBAND_NOCHANGE), tr ("setting current VFO mode"));

              // for the 2nd time because a mode change may have caused a
              // frequency change
              m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_freq, m_->vfo_roles_.rx_target (), f), tr ("setting frequency"));

              // for the second time because some rigs change mode according
              // to frequency such as the TS-2000 auto mode setting
              CAT_TRACE ("rig_set_mode mode=" << rig_strrmode (new_rx_mode));
              m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, target_vfo, new_rx_mode, RIG_PASSBAND_NOCHANGE), tr ("setting current VFO mode"));
            }
          if (state ().split ())
            {
              rmode_t tx_mode;
              pbwidth_t tx_width;
              auto rc = hamlibRigCall (m_->rig_.data (), rig_get_mode, tx_mode_vfo, &tx_mode, &tx_width);
              if (RIG_OK != rc || HamlibMode::change_required (m, tx_mode))
                {
                  hamlibRigCall (m_->rig_.data (), rig_set_mode, tx_mode_vfo, new_mode, RIG_PASSBAND_NOCHANGE);
                  restore_rx_mode ();
                }
            }
          update_mode (rx_m);
        }
    }
  else defer_frequency (RigFrequency::Path::Rx);
}

void HamlibTransceiver::do_tx_frequency (Frequency tx, MODE mode, bool no_ignore)
{
  if (tx && !m_->stream_session_->isValid ()) return;
  if (tx && frequency_refused_ && !state ().ptt ())
    {
      // The transmit frequency that goes with a refused receive frequency would be refused too.
      if (refuse_frequency (RigFrequency::Path::Tx)) return;
    }
  CAT_TRACE ("txf: " << tx << " reversed: " << m_->vfo_roles_.reversed ());

  if (WSJT_RIG_NONE_CAN_SPLIT || !m_->is_dummy_) // split is meaningless if you can't see it
    {
      auto split = tx ? RIG_SPLIT_ON : RIG_SPLIT_OFF;
      auto vfos = m_->get_vfos (tx, state ().ptt () && state ().split ());
      // auto rx_vfo = std::get<0> (vfos); // or use RIG_VFO_CURR
      auto tx_vfo = std::get<1> (vfos);

      if (tx)
        {
          // The combined operation lets Hamlib prepare the transmit VFO before
          // enabling split. Other paths still need their initial routing set up.
          if (m_->tickle_hamlib_)
            {
              if (m_->one_VFO_ || state ().ptt () || state ().split () || mode == UNK)
                {
                  CAT_TRACE ("rig_set_split_vfo split=" << split);
                  m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_split_vfo, RIG_VFO_CURR, split, tx_vfo),
                                   tr ("setting/unsetting split mode"));
                  update_split (tx);
                }
              m_->tickle_hamlib_ = false;
            }

          // just change current when transmitting with single VFO
          // addressing
          if (state ().ptt () && m_->one_VFO_)
            {
              CAT_TRACE ("rig_set_split_vfo split=" << split);
              m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_split_vfo, RIG_VFO_CURR, split, tx_vfo), tr ("setting split mode"));

              m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_freq, RIG_VFO_CURR, tx), tr ("setting frequency"));

              if (UNK != mode && m_->mode_query_works_)
                {
                  rmode_t current_mode;
                  pbwidth_t current_width;
                  auto new_mode = HamlibMode::to_hamlib (mode);
                  m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_mode, RIG_VFO_CURR, &current_mode, &current_width), tr ("getting current VFO mode"));
                  CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (current_mode) << " bw=" << current_width);

                  if (HamlibMode::change_required (mode, current_mode))
                    {
                      CAT_TRACE ("rig_set_mode mode=" << rig_strrmode (new_mode));
                      m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, RIG_VFO_CURR, new_mode, RIG_PASSBAND_NOCHANGE), tr ("setting current VFO mode"));
                    }
                }
              update_other_frequency (tx);
            }
          else if (!m_->one_VFO_ || no_ignore)   // if not single VFO addressing and not forced
            {
              HamlibRigLock const lock {m_->rig_.data ()};
              hamlib_tx_vfo_fixup fixup (m_->rig_.data (), tx_vfo);
              if (UNK != mode)
                {
                  auto new_mode = HamlibMode::to_hamlib (mode);
                  rmode_t current_mode;
                  pbwidth_t current_width;
                  int rc;
                  if (state ().split ())
                    {
                      rc = rig_get_split_mode (m_->rig_.data (), RIG_VFO_CURR, &current_mode, &current_width);
                    }
                  else
                    {
                      rc = rig_get_mode (m_->rig_.data (), tx_vfo, &current_mode, &current_width);
                    }
                  if (RIG_OK == rc && HamlibMode::satisfies_request (new_mode, current_mode))
                    {
                      new_mode = current_mode;
                    }
                  CAT_TRACE ("rig_set_split_freq_mode freq=" << tx
                             << " mode = " << rig_strrmode (new_mode));
                  m_->error_check (rig_set_split_freq_mode (m_->rig_.data (), RIG_VFO_CURR, tx, new_mode, RIG_PASSBAND_NOCHANGE), tr ("setting split TX frequency and mode"));
                }
              else
                {
                  CAT_TRACE ("rig_set_split_freq freq=" << tx);
                  m_->error_check (rig_set_split_freq (m_->rig_.data (), RIG_VFO_CURR, tx), tr ("setting split TX frequency"));
                }
              // Enable split last since some rigs (Kenwood for one) come out
              // of split when you switch RX VFO (to set split mode above for
              // example). Also the Elecraft K3 will refuse to go to split
              // with certain VFO A/B mode combinations.
              CAT_TRACE ("rig_set_split_vfo split=" << split);
              m_->error_check (rig_set_split_vfo (m_->rig_.data (), RIG_VFO_CURR, split, tx_vfo), tr ("setting split mode"));
              update_other_frequency (tx);
              update_split (tx);
              if (UNK != mode) restore_rx_mode ();
            }
          else defer_frequency (RigFrequency::Path::Tx);
        }
      else
        {
          // Disable split
          CAT_TRACE ("rig_set_split_vfo split=" << split);
          auto rc = hamlibRigCall (m_->rig_.data (), rig_set_split_vfo, RIG_VFO_CURR, split, tx_vfo);
          if (tx || (-RIG_ENAVAIL != rc && -RIG_ENIMPL != rc))
            {
              // On rigs that can't have split controlled only throw an
              // exception when an error other than command not accepted
              // is returned when trying to leave split mode. This allows
              // fake split mode and non-split mode to work without error
              // on such rigs without having to know anything about the
              // specific rig.
              m_->error_check (rc, tr ("setting/unsetting split mode"));
            }
          update_other_frequency (tx);
          update_split (tx);
        }
    }
  else defer_frequency (RigFrequency::Path::Tx);
}

void HamlibTransceiver::do_mode (MODE mode)
{
  if (!m_->stream_session_->isValid ()) return;
  CAT_TRACE (mode);

  auto vfos = m_->get_vfos (state ().split (), state ().ptt () && state ().split ());
  // auto rx_vfo = std::get<0> (vfos);
  auto tx_vfo = std::get<1> (vfos);

  rmode_t current_mode;
  pbwidth_t current_width;
  auto new_mode = HamlibMode::to_hamlib (mode);

  auto const target_vfo = m_->rx_command_vfo ();

  // The Rx VFO may want a different mode from the Tx VFO: CW uses the rig's
  // CW mode to receive while transmitting in a data mode. Only honoured with
  // two VFOs, since one cannot hold both.
  auto const rx_mode = commanded_rx_mode () == UNK ? mode : commanded_rx_mode ();
  auto const new_rx_mode = HamlibMode::to_hamlib (rx_mode);

  // only change when receiving or simplex if direct VFO addressing unavailable
  if (!(state ().ptt () && state ().split () && m_->one_VFO_))
    {
      m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_mode, target_vfo, &current_mode, &current_width), tr ("getting current VFO mode"));
      CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (current_mode) << " bw=" << current_width);

      if (HamlibMode::change_required (rx_mode, current_mode))
        {
          CAT_TRACE ("rig_set_mode mode=" << rig_strrmode (new_rx_mode));
          m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, target_vfo, new_rx_mode, RIG_PASSBAND_NOCHANGE), tr ("setting current VFO mode"));
        }
    }

  // just change current when transmitting split with one VFO mode
  if (state ().ptt () && state ().split () && m_->one_VFO_)
    {
      m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_mode, RIG_VFO_CURR, &current_mode, &current_width), tr ("getting current VFO mode"));
      CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (current_mode) << " bw=" << current_width);

      if (HamlibMode::change_required (mode, current_mode))
        {
          CAT_TRACE ("rig_set_mode mode=" << rig_strrmode (new_mode));
          m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, RIG_VFO_CURR, new_mode, RIG_PASSBAND_NOCHANGE), tr ("setting current VFO mode"));
        }
    }
  else if (state ().split () && !m_->one_VFO_)
    {
      m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_split_mode, RIG_VFO_CURR, &current_mode, &current_width), tr ("getting split TX VFO mode"));
      CAT_TRACE ("rig_get_split_mode mode=" << rig_strrmode (current_mode) << " bw=" << current_width);

      if (HamlibMode::change_required (mode, current_mode))
        {
          CAT_TRACE ("rig_set_split_mode mode=" << rig_strrmode (new_mode));
          HamlibRigLock const lock {m_->rig_.data ()};
          hamlib_tx_vfo_fixup fixup (m_->rig_.data (), tx_vfo);
          m_->error_check (rig_set_split_mode (m_->rig_.data (), RIG_VFO_CURR, new_mode, RIG_PASSBAND_NOCHANGE), tr ("setting split TX VFO mode"));
        }
      restore_rx_mode ();
    }
  // Transmitting split with one VFO, the current VFO is the Tx VFO.
  update_mode (state ().ptt () && state ().split () && m_->one_VFO_ ? mode : rx_mode);
}

// Some backends write the split Tx mode through the Rx VFO: Hamlib's
// FT-991 drops split with VFO A as the Tx VFO for the write, and rigctld
// without --vfo sends a targeted mode to the current VFO. Where the Rx VFO
// has a mode of its own, read it back after such a write and put it back.
void HamlibTransceiver::restore_rx_mode ()
{
  auto const rx_mode = commanded_rx_mode ();
  if (UNK == rx_mode || !m_->mode_query_works_ || m_->one_VFO_ || state ().ptt ()) return;
  auto const target = m_->rx_command_vfo ();
  rmode_t current;
  pbwidth_t width;
  m_->error_check (hamlibRigCall (m_->rig_.data (), HamlibMode::get_uncached_mode, target, &current, &width),
                   tr ("getting current VFO mode"));
  CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (current) << " bw=" << width);
  if (!HamlibMode::change_required (rx_mode, current)) return;
  auto const wanted = HamlibMode::to_hamlib (rx_mode);
  CAT_TRACE ("Rx VFO mode lost to a split write; rig_set_mode mode=" << rig_strrmode (wanted));
  m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_mode, target, wanted, RIG_PASSBAND_NOCHANGE),
                   tr ("setting current VFO mode"));
}

void HamlibTransceiver::do_poll ()
{
  freq_t f;
  rmode_t m;
  pbwidth_t w;
  split_t s;

#if HAVE_HAMLIB_IQ_API
  // The radio closed the connection: the Flex backend marks the link down but keeps answering a
  // frequency poll from its cache, so the loss has to be read here to be seen.
  if (m_->iq_receiver_
      && RIG_COMM_STATUS_DISCONNECTED == HAMLIB_STATE (m_->rig_.data ())->comm_status)
    {
      throw error {connection_lost_prefix () + QStringLiteral (": ")
          + QString::fromUtf8 (rig_strcommreason (HAMLIB_STATE (m_->rig_.data ())->comm_reason))};
    }
#endif

  // The user chose another IQ stream rate: reopen the stream at it. Not while transmitting.
  // A stream a failed rate change left closed is reopened by the next rate that is not the refused one,
  // and one that ended with a read error by any other rate.
  if (m_->iq_receiver_
      && (m_->iq_stopped_ || m_->iq_receiver_->rateHz () != IqStreamRate::requested ().load ())
      && m_->iq_rate_refused_ != IqStreamRate::requested ().load () && !state ().ptt ())
    {
      int const rate = IqStreamRate::requested ().load ();
      int const previous = m_->iq_receiver_->rateHz ();
      std::string why;
      if (m_->iq_receiver_->start (m_->rig_.data (), rate, &why))
        {
          m_->iq_stopped_ = false;
          m_->iq_rate_refused_ = 0;
          m_->iq_receiver_->setDialHz (static_cast<double> (state ().frequency ()));
          m_->iq_retunes_ = 0;
          Q_EMIT receiveStatus (tr ("Radio IQ: stream restarted at %1 kHz").arg (rate / 1000));
        }
      else
        {
          // start() closed the stream it replaced: open it again at the rate it had
          m_->iq_rate_refused_ = rate;
          std::string again_why = why;
          bool const again = previous != rate
            && m_->iq_receiver_->start (m_->rig_.data (), previous, &again_why);
          m_->iq_stopped_ = !again;
          if (again) m_->iq_receiver_->setDialHz (static_cast<double> (state ().frequency ()));
          Q_EMIT receiveStatus (again
                                ? tr ("Radio IQ at %1 kHz: %2; staying at %3 kHz").arg (rate / 1000)
                                    .arg (QString::fromStdString (why)).arg (previous / 1000)
                                : tr ("Radio IQ at %1 kHz: %2; the stream is stopped: %3").arg (rate / 1000)
                                    .arg (QString::fromStdString (why)).arg (QString::fromStdString (again_why)));
        }
    }
  else if (m_->iq_receiver_ && !m_->iq_stopped_
           && m_->iq_receiver_->rateHz () == IqStreamRate::requested ().load ())
    {
      // back at the running rate: a later choice of the refused one is tried again
      m_->iq_rate_refused_ = 0;
    }

  // A new IQ slice may ignore the tune sent while it is being created and
  // stay where the radio put it. If the receiver cannot place the dial in the
  // stream, ask the radio again, a few times, a few seconds apart.
  if (m_->iq_receiver_ && m_->iq_receiver_->running ())
    {
      auto const status = m_->iq_receiver_->status ();
      auto const now_ms = QDateTime::currentMSecsSinceEpoch ();
      auto const dial = state ().frequency ();
      // Not while keyed: the 1 Hz step would move the slice that is transmitting. The attempts are not
      // used up, so the re-tune is made once the transmission has ended.
      if (status.centre_hz > 0.0 && !status.in_range && dial && !state ().ptt ()
          && m_->iq_retunes_ < 4 && now_ms - m_->iq_last_retune_ms_ > 4000)
        {
          m_->iq_last_retune_ms_ = now_ms;
          ++m_->iq_retunes_;
          CAT_TRACE ("IQ center " << static_cast<long long> (status.centre_hz) << " does not cover the dial; re-tuning to "
                     << dial << " (attempt " << m_->iq_retunes_ << ')');
          // The same path as a tune requested by the application, so the
          // radio gets the same command. Hamlib does not send a frequency it
          // believes is already set, so step 1 Hz away on the same VFO first.
          vfo_t const target_vfo = has_vfo (m_->rig_.data (), RIG_VFO_B) ? RIG_VFO_CURR : RIG_VFO_MAIN;
          hamlibRigCall (m_->rig_.data (), rig_set_freq, target_vfo, static_cast<freq_t> (dial) + 1);
          try
            {
              invoke_frequency (dial, UNK, true);
            }
          catch (std::exception const& e)
            {
              CAT_TRACE ("IQ re-tune failed: " << e.what ());
            }
        }
      if (status.in_range) m_->iq_retunes_ = 0;
    }

  if (m_->iq_receiver_ && m_->iq_receiver_->running ())
    {
      // What the radio says its antennas are, so the window shows the truth.
      value_t option;
      std::memset (&option, 0, sizeof option);
      ant_t curr {RIG_ANT_NONE}, tx_ant {RIG_ANT_NONE}, rx_ant {RIG_ANT_NONE};
      vfo_t const ant_vfo = has_vfo (m_->rig_.data (), RIG_VFO_B) ? RIG_VFO_CURR : RIG_VFO_MAIN;
      if (RIG_OK == hamlibRigCall (m_->rig_.data (), rig_get_ant, ant_vfo, RIG_ANT_CURR, &option, &curr, &tx_ant, &rx_ant))
        {
          auto const port = [] (ant_t a) {
            for (int i = 0; i < 6; ++i) if (a == (RIG_ANT_1 << i)) return i + 1;
            return 0;
          };
          Q_EMIT antennasReported (port (rx_ant), port (tx_ant));
        }
    }

  if (m_->get_vfo_works_ && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_VFO))
    {
      vfo_t v;
      m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_vfo, &v), tr ("getting current VFO")); // has side effect of establishing current VFO inside hamlib
      CAT_TRACE ("VFO=" << rig_strvfo (v));
      m_->vfo_roles_.observe_active_vfo (v, state ().ptt () && state ().split ());
    }

  if ((WSJT_RIG_NONE_CAN_SPLIT || !m_->is_dummy_)
      && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_SPLIT_VFO) && m_->split_query_works_)
    {
      vfo_t v {RIG_VFO_NONE};		// so we can tell if it doesn't get updated :(
      auto rc = hamlibRigCall (m_->rig_.data (), rig_get_split_vfo, RIG_VFO_CURR, &s, &v);
      if (-RIG_OK == rc && RIG_SPLIT_ON == s)
        {
          CAT_TRACE ("rig_get_split_vfo split=" << s << " VFO=" << rig_strvfo (v));
          update_split (true);
        }
      else if (-RIG_OK == rc)	// not split
        {
          CAT_TRACE ("rig_get_split_vfo split=" << s << " VFO=" << rig_strvfo (v));
          update_split (false);
        }
      else
        {
          // Some rigs (Icom) don't have a way of reporting SPLIT
          // mode
          CAT_TRACE ("rig_get_split_vfo can't do on this rig");
          // just report how we see it based on prior commands
          m_->split_query_works_ = false;
        }
    }

  if (m_->freq_query_works_)
    {
      // only read if possible and when receiving or simplex
      if (!state ().ptt () || !state ().split ())
        {
          m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_freq, m_->vfo_roles_.rx_target (), &f), tr ("getting current VFO frequency"));
          f = std::round (f);
          CAT_TRACE ("rig_get_freq frequency=" << Radio::frequency (f));
          update_rx_frequency (f);
          // The slice can be moved at the radio, and the IQ audio is made around its frequency. While
          // keyed the reading can be the transmit frequency.
          if (m_->iq_receiver_ && !state ().ptt ()) m_->iq_receiver_->setDialHz (f);
        }

      if ((WSJT_RIG_NONE_CAN_SPLIT || !m_->is_dummy_)
          && state ().split ()
          && (rig_get_caps_int (m_->model_, RIG_CAPS_TARGETABLE_VFO) & RIG_TARGETABLE_FREQ)
          && !m_->one_VFO_)
        {
          // only read "other" VFO if in split, this allows rigs like
          // FlexRadio to work in Kenwood TS-2000 mode despite them
          // not having a FB; command

          // we can only probe current VFO unless rig supports reading
          // the other one directly because we can't glitch the Rx
          auto vfos = m_->vfo_roles_.resolve (rx_vfo (m_->rig_.data ()), tx_vfo (m_->rig_.data ()));
          m_->error_check (hamlibRigCall (m_->rig_.data (), rig_get_freq, std::get<1> (vfos), &f), tr ("getting other VFO frequency"));
          f = std::round (f);
          CAT_TRACE ("rig_get_freq other VFO=" << f);
          update_other_frequency (f);
        }
    }

  // only read when receiving or simplex if direct VFO addressing unavailable
  if ((!state ().ptt () || !state ().split ())
      && m_->mode_query_works_)
    {
      // We have to ignore errors here because Yaesu FTdx... rigs can
      // report the wrong mode when transmitting split with different
      // modes per VFO. This is unfortunate because that is exactly
      // what you need to do to get 4kHz Rx b.w and modulation into
      // the rig through the data socket or USB. I.e.  USB for Rx and
      // DATA-USB for Tx.
      auto rc = hamlibRigCall (m_->rig_.data (), rig_get_mode, m_->vfo_roles_.rx_target (), &m, &w);
      if (RIG_OK == rc)
        {
          CAT_TRACE ("rig_get_mode mode=" << rig_strrmode (m) << " bw=" << w);
          observe_mode (HamlibMode::from_hamlib (m));
        }
      else
        {
          CAT_TRACE ("rig_get_mode mode failed with rc: " << rc << " ignoring");
        }
    }

  if (ptt_port_configured (m_->rig_.data ()) && rig_get_function_ptr (m_->model_, RIG_FUNCTION_GET_PTT))
  {
    ptt_t p;
    auto rc = hamlibRigCall (m_->rig_.data (), rig_get_ptt, RIG_VFO_CURR, &p);
    if (-RIG_ENAVAIL != rc && -RIG_ENIMPL != rc) // may fail if
      // Net rig ctl and target doesn't
      // support command
      {
        m_->error_check (rc, tr ("getting PTT state"));
        CAT_TRACE ("rig_get_ptt PTT=" << p);
        update_PTT (!(RIG_PTT_OFF == p));
     }
   }

  if (ptt_on_) {
    // update PWR and SWR
    value_t strength;
    int rc;
    if (do_swr_) {
        rc = hamlibRigCall (m_->rig_.data (), rig_get_level, RIG_VFO_CURR, RIG_LEVEL_SWR, &strength);
        if (RIG_OK == rc && ptt_on_) {
          // printf ("SWR %.3f\n",strength.f);
          if (strength.f >= 1.000)
          {
            update_swr (strength.f*100);
          }
          else
          {
            update_swr (0);
          }
        } else {
          CAT_TRACE ("rig_get_level RIG_LEVEL_SWR failed with rc:" << rc << "ignoring");
          update_swr (0);
        }
    }
    if (do_pwr_) {
      rc = hamlibRigCall (m_->rig_.data (), rig_get_level, RIG_VFO_CURR, RIG_LEVEL_RFPOWER_METER_WATTS, &strength);
      if (RIG_OK == rc) {
          update_power (strength.f*1000);
      } else {
          CAT_TRACE ("rig_get_level RFPOWER_METER_WATTS failed with rc:" << rc << "ignoring");
          update_power (0);
      }
    } else  update_power (0);
  } else {
    update_power (0);
    update_swr (0);
  }
}

void HamlibTransceiver::do_ptt (bool on)
{
    CAT_TRACE ("PTT: " << on << " " << state () << " reversed=" << m_->vfo_roles_.reversed ());
  if (on && !m_->stream_session_->isValid ())
    throw error {tr ("Rig connection was cancelled")};
  if (m_->iq_receiver_) m_->iq_receiver_->setKeyed (on);
  if (on) m_->stream_session_->setTransmitting (true);
  // The radio answered with an error status, which the Flex backend returns as -RIG_EPROTO, or as
  // -RIG_ERJCTED in newer versions (a lost connection is a timeout or an I/O error): the connection
  // is alive and the radio refused, because its interlock inhibits Tx or because another client is
  // keyed.
  auto const radio_refused = [this] (int rc) {
    return interlock_refusal_ && (-RIG_EPROTO == rc || -RIG_ERJCTED == rc);
  };
  auto const interlock_text = [] (int rc, unsigned lines_before) {
    return impl::interlock_lines_ != lines_before
      || QString {rigerror (rc)}.contains ("Interlock", Qt::CaseInsensitive);
  };
  if (on)
    {
       if (ptt_port_configured (m_->rig_.data ()))
        {
          ptt_on_ = true;
          CAT_TRACE ("rig_set_ptt PTT=true");
          auto ptt_type = rig_get_caps_int (m_->model_, RIG_CAPS_PTT_TYPE);
          auto const interlock_lines_before = impl::interlock_lines_.load ();
          auto const rc = hamlibRigCall (m_->rig_.data (), rig_set_ptt, RIG_VFO_CURR
                                       , RIG_PTT_RIG_MICDATA == ptt_type && m_->back_ptt_port_
                                       ? RIG_PTT_ON_DATA : RIG_PTT_ON);
          if (radio_refused (rc) || (interlock_refusal_ && -RIG_ENAVAIL == rc))
            {
              // A refusal (Tx is inhibited on this band, another client is keyed, or the slice
              // belongs to another multiFLEX station) is not a connection failure: closing the rig
              // would drop CAT and, for Radio IQ, the IQ stream and its slice.
              ptt_on_ = false;
              if (m_->iq_receiver_) m_->iq_receiver_->setKeyed (false);
              m_->stream_session_->setTransmitting (false);
              key_down_refused ();
              // Before the notice: the application's stop clears the status line.
              Q_EMIT keyDownRefused ();
              Q_EMIT receiveStatus (-RIG_ENAVAIL == rc
                                    ? tr ("The radio refused to transmit: this slice belongs to another station or is unavailable")
                                    : interlock_text (rc, interlock_lines_before)
                                    ? tr ("The radio refused to transmit: its interlock is preventing transmission")
                                    : tr ("The radio refused to transmit: another client may be transmitting"));
              update_PTT (false);
              return;
            }
          m_->error_check (rc, tr ("setting PTT on"));
        }
    }
  else
    {
      if (ptt_port_configured (m_->rig_.data ()))
        {
          auto const was_keyed = ptt_on_;
          CAT_TRACE ("rig_set_ptt PTT=false");
          auto const interlock_lines_before = impl::interlock_lines_.load ();
          auto const rc = hamlibRigCall (m_->rig_.data (), rig_set_ptt, RIG_VFO_CURR, RIG_PTT_OFF);
          if (radio_refused (rc) && interlock_text (rc, interlock_lines_before) && !was_keyed)
            {
              // This client never keyed, and nothing is keyed while Tx is inhibited, so there is
              // nothing to turn off (the rig is opened with a PTT off): not a failure of the
              // connection. The message history is shared, so after our own key-down it does not
              // show that the radio stopped transmitting.
              Q_EMIT receiveStatus (tr ("The radio's Tx is inhibited: its interlock is preventing transmission"));
            }
          else if (radio_refused (rc) && !was_keyed)
            {
              // This client is not transmitting, so there is nothing to turn off; the radio refuses
              // while another client is keyed. A refused unkey of our own transmission still fails.
              Q_EMIT receiveStatus (tr ("The radio refused PTT off: another client may be transmitting"));
            }
          else
            {
              m_->error_check (rc, tr ("setting PTT off"));
            }
          // only now: after a failed unkey the retry while closing must still see that we keyed
          ptt_on_ = false;
        }
    }

  if (!on) m_->stream_session_->setTransmitting (false);
  update_PTT (on);
}

// pass in false if any post_action is needed for a rig -- don't know of any as of 2024-04-14
void HamlibTransceiver::do_tune (bool on)
{
  if (on && !m_->stream_session_->isValid ()) return;
  CAT_TRACE ("Tune: " << on << " " << state ());
  if (on)
    {
       if (ptt_port_configured (m_->rig_.data ()))
        {
          // some models list the command but have no function for it
          if (!rig_has_vfo_op (m_->rig_.data (), RIG_OP_TUNE)
              || !rig_get_function_ptr (m_->model_, RIG_FUNCTION_VFO_OP))
            {
              Q_EMIT tunerUnavailable ();
              return;
            }
          update_PTT (true); // we'll change the PTT button while we do this
          CAT_TRACE ("rig_vfo_opt RIG_VFO_OP_TUNE=" << on);
          // ptt button will stay lit if error message is displaye
          auto const rc = hamlibRigCall (m_->rig_.data (), rig_vfo_op, RIG_VFO_CURR, RIG_OP_TUNE);
          // A refusal is not a connection failure: the radio may have no tuner installed, or may not
          // be able to transmit now.
          bool const refused = -RIG_ERJCTED == rc || -RIG_ENAVAIL == rc || -RIG_ENIMPL == rc;
          if (!refused) m_->error_check (rc, "turning TUNE on");
          update_PTT (false);
          if (refused) Q_EMIT tunerRefused ();
        }
    }
#if 0
  else // do we need to be able to turn PTT off on anybody?
    {
      if (ptt_port_configured (m_->rig_.data ()))
        {
          ptt_on_ = false;
          CAT_TRACE ("rig_set_ptt PTT=false");
          m_->error_check (hamlibRigCall (m_->rig_.data (), rig_set_ptt, RIG_VFO_CURR, RIG_PTT_OFF), tr ("setting PTT off"));
        }
    }
#endif
}
