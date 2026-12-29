#ifndef TRANSCEIVER_BASE_HPP__
#define TRANSCEIVER_BASE_HPP__

#include <stdexcept>
#include <functional>
#include <optional>

#include <QList>
#include <QPair>
#include <QString>
#include <QElapsedTimer>

#include "Logger.hpp"
#include "Transceiver.hpp"

class QTimer;

//
// Base Transceiver Implementation
//
//  Behaviour common to all Transceiver implementations.
//
// Collaborations
//
//  Implements the Transceiver abstract  interface as template methods
//  and provides  a new abstract interface  with similar functionality
//  (do_XXXXX operations). Provides and  calls abstract interface that
//  gets  called post  the above  operations (do_post_XXXXX)  to allow
//  caching implementation etc.
//
//  A  key factor  is  to  catch all  exceptions  thrown by  sub-class
//  implementations where  the template method  is a Qt slot  which is
//  therefore  likely  to  be  called   by  Qt  which  doesn't  handle
//  exceptions. Any exceptions are converted to Transceiver::failure()
//  signals.
//
//  Sub-classes update the stored state via a protected interface.
//
// Responsibilities:
//
//  Wrap incoming  Transceiver messages catching all  exceptions in Qt
//  slot driven  messages and converting  them to Qt signals.  This is
//  done because exceptions  make concrete Transceiver implementations
//  simpler  to   write,  but  exceptions  cannot   cross  signal/slot
//  boundaries  (especially across  threads).  This  also removes  any
//  requirement for the client code to handle exceptions.
//
//  Maintain the  state of the  concrete Transceiver instance  that is
//  passed back via  the Transceiver::update(TransceiverState) signal,
//  it   is  still   the   responsibility   of  concrete   Transceiver
//  implementations to emit  the state_change signal when  they have a
//  status update.
//
//  Maintain    a   go/no-go    status   for    concrete   Transceiver
//  implementations  ensuring only  a valid  sequence of  messages are
//  passed. A concrete Transceiver instance  must be started before it
//  can receive  messages, any exception thrown  takes the Transceiver
//  offline.
//
//  Implements methods  that concrete Transceiver  implementations use
//  to update the Transceiver state.  These do not signal state change
//  to  clients  as  this  is   the  responsibility  of  the  concrete
//  Transceiver implementation, thus allowing multiple state component
//  updates to be signalled together if required.
//
class TransceiverBase
  : public Transceiver
{
  Q_OBJECT;

protected:
  static constexpr unsigned polls_to_stabilize = 3;
  TransceiverBase (logger_type * logger, QObject * parent)
    : Transceiver {logger, parent}
    , last_sequence_number_ {0}
  {}

public:
  //
  // Implement the Transceiver abstract interface.
  //
  void start (unsigned sequence_number) noexcept override final;
  void set (TransceiverState const&,
            unsigned sequence_number) noexcept override final;
  void stop () noexcept override final;

  //
  // Query operations
  //
  TransceiverState const& state () const {return actual_;}

protected:
  // The Rx VFO mode the current command asks for, or UNK when it wants the
  // same mode on both VFOs. state () is the rig's observed state, so it
  // cannot answer this.
  MODE commanded_rx_mode () const {return commanded_rx_mode_;}

  //
  // Error exception which is thrown to signal unexpected errors.
  //
  struct error
    : public std::runtime_error
  {
    explicit error (char const * const msg) : std::runtime_error (msg) {}
    explicit error (QString const& msg) : std::runtime_error (msg.toStdString ()) {}
  };

  // Template methods that sub classes implement to do what they need to do.
  //
  // These methods may throw exceptions to signal errors.
  virtual int do_start () = 0;  // returns resolution, See Transceiver::resolution
  virtual void do_post_start () {}

  virtual void do_stop () = 0;
  virtual void do_post_stop () {}

  virtual void do_frequency (Frequency, MODE, bool no_ignore) = 0;
  virtual void do_post_frequency (Frequency, MODE) {}

  virtual void do_tx_frequency (Frequency, MODE, bool no_ignore) = 0;
  virtual void do_post_tx_frequency (Frequency, MODE) {}

  virtual void do_mode (MODE) = 0;
  virtual void do_post_mode (MODE) {}

  virtual void do_ptt (bool = true) = 0;
  virtual void do_post_ptt (bool = true) {}

  // Called first at shutdown: end a key-down that is not confirmed yet, for which do_ptt (false) may do
  // nothing.
  virtual void do_cancel_key_down () {}
  
  // this is the rig tuning -- use false if need to turn off tune -- do we need that for anyone?
  virtual void do_audio (bool = false) {}
  virtual void do_tune (bool = false) {}
  virtual void do_period (double) {}
  virtual void do_receive_policy (ReceivePolicy) {}
  virtual void do_receive_context (quint64) {}
  virtual void do_blocksize (qint32) {}
  virtual void do_rx_antenna (int) {}
  // false: the radio refused the center, so the request stays and a later set () repeats it
  virtual bool do_iq_center (double) {return true;}
  virtual void do_iq_attenuation (int) {}
  virtual void do_tx_antenna (int) {}
  virtual void do_spread(double) {}
  virtual void do_nsym(int) {}
  virtual void do_trfrequency(double) {}
  virtual void do_volume (qreal) {}
  virtual void do_txvolume (qreal) {}
  virtual void do_modulator_start (TxEvidence::TxRequest const&) {}
  virtual void do_modulator_stop(bool) {}

  virtual bool do_pre_update () {return true;}
  virtual bool frequency_readback_expected (RigFrequency::Path, Frequency) const {return false;}
  virtual unsigned frequency_stabilize_polls () const {return polls_to_stabilize;}
  virtual bool mode_readback_expected () const {return false;}
  virtual int mode_stabilize_ms () const {return static_cast<int> (polls_to_stabilize * 500);}
  virtual void refresh_mode_observation () {}

  void invoke_frequency (Frequency, MODE, bool no_ignore);
  void invoke_tx_frequency (Frequency, MODE, bool no_ignore);

  // sub classes report rig state changes with these methods
  void update_rx_frequency (Frequency, RigFrequency::Basis = RigFrequency::Basis::Retained);
  void update_other_frequency (Frequency = 0, RigFrequency::Basis = RigFrequency::Basis::Retained);
  void invalidate_frequency_readback (RigFrequency::Path);
  void defer_frequency (RigFrequency::Path);
  // Whether the frequency being set comes from a request, not from the transceiver itself.
  bool applying_frequency_request (RigFrequency::Path path) const
  {
    return active_frequency_result_[path == RigFrequency::Path::Tx];
  }
  // Defers a request that the radio refused; false when no request is being applied or when keying.
  bool refuse_frequency (RigFrequency::Path);
  void fail_pending_frequencies ();
  void frequency_poll_complete ();
  void update_split (bool);
  void update_mode (MODE);
  void observe_mode (MODE);
  void confirm_mode_readback (MODE);
  void update_PTT (bool = true);
  // The radio refused the key-down just attempted; a later send of the same
  // PTT-on state is ignored until a state with PTT off arrives.
  void key_down_refused () {ptt_refused_ = true;}
  void update_level (int = 0);
  void update_power (unsigned int = 0);
  void update_swr (unsigned int = 0);
  void update_tuning_ranges (RigFrequency::Ranges const&);

  // Calling this eventually triggers the Transceiver::update(State) signal.
  void update_complete (bool force_signal = false);

  // sub class may asynchronously take the rig offline by calling this
  void offline (QString const& reason);

  // The Tx frequency (0 when not split) and the Rx frequency of the keying
  // attempt, for a sub class to verify before it sends the key-down: VFO B
  // when split, VFO A when not. They are taken from the set () that turns PTT
  // on and replaced only by a newer accepted request for the path, not by any
  // other state that has PTT on. They are set before any frequency work, so
  // the waits of the same set () can read them.
  Frequency key_tx_frequency () const {return key_tx_frequency_;}
  Frequency key_rx_frequency () const {return key_rx_frequency_;}

  // set () records a PTT-on request before it does any frequency work and
  // clears it when a PTT-off is held during a wait, or once a PTT-off that
  // is not held has been sent. A PTT-off that arrives while a PTT-on waits
  // therefore clears it, and the frequency work of a PTT-off is not counted
  // as keyed. A sub class that waits before keying checks it afterwards.
  // set () reconciles it with the actual state at its end; after a failure,
  // shutdown () clears it.
  bool ptt_request_pending () const {return requested_.ptt ();}

  // A sub class whose set () can be re-entered from a wait returns true while
  // the PTT-on in keying must not run inside that wait; it runs when set ()
  // returns.
  virtual bool ptt_on_must_wait (TransceiverState const&) const {return false;}

  // True while the sub class is inside a frequency wait that a nested set ()
  // must not re-enter. set () combines it with a PTT-on that is not keyed yet:
  // a nested PTT-off then cancels the keying at once and the rest of its state
  // runs when the set () that waits returns.
  virtual bool frequency_wait_active () const {return false;}

  // True while a key-down or key-up command is waiting for its
  // acknowledgement, so that no further PTT command can be sent yet. States
  // that arrive meanwhile are held until the set () that waits returns.
  virtual bool ptt_acknowledgement_pending () const {return false;}

  // A frequency operation was established: from the backend's own readback,
  // from a late one, because the radio already was there, or from a result
  // already on record. The hook can fire more than once per operation.
  virtual void frequency_established (RigFrequency::Path) {}

private:
  friend class TestTransceiverFrequency;

  void startup ();
  void shutdown ();
  void run_postponed ();
  bool maybe_low_resolution (Frequency low_res, Frequency high_res);
  void apply_frequency (TransceiverState const&, RigFrequency::Path, bool force);
  void frequency_evidence (RigFrequency::Path, Frequency, RigFrequency::Basis);
  void begin_mode_command (TransceiverState const&, unsigned sequence_number);
  void track_mode (MODE observed);
  void finish_mode_command (unsigned sequence_number);
  void hold_mode_command (unsigned sequence_number);
  void settle_mode ();
  void publish_mode_observation ();
  void publish_mode_status (MODE, ModeStatusKind, unsigned sequence_number);

  // use this convenience class to notify in update methods
  class may_update
  {
  public:
    explicit may_update (TransceiverBase * self, bool force_signal = false)
      : self_ {self}
      , force_signal_ {force_signal}
    {}
    ~may_update () {self_->update_complete (force_signal_);}
  private:
    TransceiverBase * self_;
    bool force_signal_;
  };

  TransceiverState requested_;
  bool partial_split_ {false};
  bool ptt_refused_ {false};
  Frequency key_tx_frequency_ {0};
  Frequency key_rx_frequency_ {0};
  RigFrequency::Request key_tx_request_;
  RigFrequency::Request key_rx_request_;
  unsigned set_depth_ {0};
  unsigned frequency_setter_depth_[2] {0, 0};
  bool replaying_ {false};
  QList<QPair<TransceiverState, unsigned>> postponed_;
  TransceiverState actual_;
  MODE commanded_rx_mode_ = UNK;
  TransceiverState last_;
  unsigned last_sequence_number_;    // from set state operation
  RigFrequency::Request active_frequency_[2];
  RigFrequency::Result * active_frequency_result_[2] {nullptr, nullptr};
  RigFrequency::Result frequency_results_[2];
  RigFrequency::Basis frequency_basis_[2] {RigFrequency::Basis::Retained, RigFrequency::Basis::Retained};
  quint64 frequency_readback_serial_[2] {0, 0};
  std::optional<bool> polled_split_;
  unsigned frequency_polls_remaining_[2] {0, 0};
  quint64 frequency_generation_ {0};
  quint64 frequency_serial_ {0};
  Frequency frequency_resolution_ {1};
  bool failure_reported_ {false};
  bool period_applied_ {false};
  double applied_period_ {0.0};
  QTimer * mode_timer_ {nullptr};
  std::function<qint64 ()> mode_now_ {[] {
    QElapsedTimer clock;
    clock.start ();
    return clock.msecsSinceReference ();
  }};
  std::optional<qint64> mode_settling_started_;
  MODE mode_expected_ {UNK};
  MODE mode_observed_ {UNK};
  MODE mode_published_ {UNK};
  ModeStatusKind mode_published_kind_ {ModeStatusKind::Unavailable};
  Frequency mode_frequency_ {0};
  unsigned mode_sequence_ {0};
  unsigned mode_observation_sequence_ {0};
  bool mode_command_active_ {false};
  bool mode_settling_ {false};
  bool mode_held_ {false};
  bool mode_observation_pending_ {false};
};

// some loggimg macros
#define CAT_TRACE(MSG) LOG_LOG_LOCATION (logger (), trace, MSG)
#define CAT_DEBUG(MSG) LOG_LOG_LOCATION (logger (), debug, MSG)
#define CAT_INFO(MSG) LOG_LOG_LOCATION (logger (), info, MSG)
#define CAT_WARNING(MSG) LOG_LOG_LOCATION (logger (), warning, MSG)
#define CAT_ERROR(MSG) LOG_LOG_LOCATION (logger (), error, MSG)
#define CAT_FATAL(MSG) LOG_LOG_LOCATION (logger (), fatal, MSG)

// some trace macros
#if WSJT_TRACE_CAT
#define TRACE_CAT(FAC, MSG) qDebug () << QString {"%1::%2:"}.arg ((FAC)).arg (__func__) << MSG
#else
#define TRACE_CAT(FAC, MSG)
#endif

#if WSJT_TRACE_CAT && WSJT_TRACE_CAT_POLLS
#define TRACE_CAT_POLL(FAC, MSG) qDebug () << QString {"%1::%2:"}.arg ((FAC)).arg (__func__) << MSG
#else
#define TRACE_CAT_POLL(FAC, MSG)
#endif


#endif
