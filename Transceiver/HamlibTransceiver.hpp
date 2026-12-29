#ifndef HAMLIB_TRANSCEIVER_HPP_
#define HAMLIB_TRANSCEIVER_HPP_

#include <memory>

#include <QString>

#include "TransceiverFactory.hpp"
#include "PollingTransceiver.hpp"
#include "pimpl_h.hpp"

class HamlibStreamSession;

// hamlib transceiver and PTT mostly delegated directly to hamlib Rig class
class HamlibTransceiver final
  : public PollingTransceiver
{
  Q_OBJECT                      // for translation context

public:
  static void register_transceivers (logger_type *, TransceiverFactory::Transceivers *);
  // Routes Hamlib's log to the logger; do_ptt's interlock refusal check
  // depends on it.
  static void install_log_callback (logger_type *);
  static void unregister_transceivers ();

  explicit HamlibTransceiver (logger_type *, unsigned model_number, TransceiverFactory::ParameterPack const&,
                              QObject * parent = nullptr);
  explicit HamlibTransceiver (logger_type *, TransceiverFactory::PTTMethod ptt_type, QString const& ptt_port,
                              QObject * parent = nullptr);
  ~HamlibTransceiver ();

  std::shared_ptr<HamlibStreamSession> streamSession () const;

  // With the radio's IQ stream in use, a PTT-on that the radio refuses with
  // an interlock message leaves the rig open (closing it would also lose the
  // stream and its slice). Set when the IQ receiver is created; tests set it
  // directly.
  void treat_interlock_as_refusal (bool on) { interlock_refusal_ = on; }

  // The dial the IQ receive audio is made around, 0 without an IQ receiver (for tests).
  double iq_dial_hz () const;

private:
  void load_user_settings ();
  int do_start () override;
  void do_stop () override;
  void do_frequency (Frequency, MODE, bool no_ignore) override;
  void frequency_established (RigFrequency::Path path) override
  {
    // also when the radio was on the requested frequency already and nothing was sent
    if (RigFrequency::Path::Rx == path) frequency_refused_ = false;
  }
  void do_tx_frequency (Frequency, MODE, bool no_ignore) override;
  void do_mode (MODE) override;
  void restore_rx_mode ();
  void do_ptt (bool) override;
  void do_tune (bool) override;
  void do_audio (bool) override;
  void do_period (double) override;
  void do_rx_antenna (int) override;
  bool do_iq_center (double) override;
  void do_iq_attenuation (int) override;
  void do_tx_antenna (int) override;
  void do_blocksize (qint32) override;

  void do_poll () override;
  bool frequency_readback_expected (RigFrequency::Path, Frequency) const override;
  bool mode_readback_expected () const override;

  bool ptt_on_ = false;
  bool interlock_refusal_ = false;
  bool frequency_refused_ = false;   // the radio refused the last receive frequency requested
  bool do_pwr_ = false;
  bool do_swr_ = false;

  class impl;
  pimpl<impl> m_;
};

#endif
