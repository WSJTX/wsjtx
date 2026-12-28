#ifndef TRANSCEIVER_HPP__
#define TRANSCEIVER_HPP__

#include <iosfwd>

#include <boost/log/trivial.hpp>
#include <boost/log/sources/severity_channel_logger.hpp>

#include <QObject>
#include <QByteArray>

#include "qt_helpers.hpp"
#include "Radio.hpp"
#include "FrequencyControl.hpp"
#include "Audio/TxAudioQueue.hpp"
#include "Audio/TxIdentity.hpp"
#include "Audio/TxPlaybackEvidence.hpp"
#include "Audio/TxRequest.hpp"
#include "ReceiveAudio.hpp"
#include "Audio/IqSpectrum.hpp"
#include "JttyReceiveAudio.hpp"

class QString;

// Qt 5 moc generates unqualified argument names for these value types.
using TxSessionId = TxEvidence::TxSessionId;
using TxGeneration = TxEvidence::TxGeneration;
using TxStartSnapshot = TxEvidence::TxStartSnapshot;
using TxRawPlayoutSnapshot = TxEvidence::TxRawPlayoutSnapshot;
using TxRequest = TxEvidence::TxRequest;

//
// Abstract Transceiver Interface
//
//  This is  the minimal  generic interface  to a  rig as  required by
//  wsjtx.
//
// Responsibilities
//
//  Provides a  Qt slot  to set  the frequency, mode  and PTT  of some
//  transceiver. This is a Qt slot so  that it may be invoked across a
//  thread boundary.
//
//  Provides a synchronisation Qt slot  which should be implemented in
//  sub-classes in such a way that  normal operation of the rig is not
//  disturbed.  This  is  intended  to   be  use  to  poll  rig  state
//  periodically and changing  VFO to read the other  VFO frequency or
//  mode for  example should  not be  done since  the operator  may be
//  tuning the VFO at the time and would be surprised by an unprompted
//  VFO change.
//
//  Provides a control interface using Qt  slots to start and stop the
//  rig control and PTT connections.
//
//  These  are Qt  slots rather  than the  constructor and  destructor
//  because   it   is   expected   that   the   concrete   Transceiver
//  implementations will run in a  separate thread from where they are
//  constructed.
//
//  Qt signals are defined to notify clients of asynchronous rig state
//  changes and failures.  These can and are expected  to cross thread
//  boundaries.
//
//  A  signal   finished()  is   defined  that   concrete  Transceiver
//  implementations must emit when they are ripe for destruction. This
//  is  intended to  be  used  by clients  that  move the  Transceiver
//  instance to  a thread  and need  to use  QObject::deleteLater() to
//  safely dispose of the Transceiver instance. Implementations should
//  expect Qt  slot calls  after emitting  finished, it  is up  to the
//  implementation whether these slot invocations are ignored.
//
class Transceiver
  : public QObject
{
  Q_OBJECT

public:
  // Start of the error text of a radio IQ rig whose connection the radio closed. The rig is opened
  // again after a pause and the application then restores the antennas, the dial and Monitor (a new
  // connection gets a new slice at the radio's defaults).
  static QString connection_lost_prefix () {return QStringLiteral ("The connection to the radio was lost");}

  using Frequency = Radio::Frequency;
  using logger_type = boost::log::sources::severity_channel_logger_mt<boost::log::trivial::severity_level>;

protected:
  Transceiver (logger_type *, QObject * parent);
  logger_type& logger () const {return *logger_;}

public:
  virtual ~Transceiver () {}

  // While one of these is alive on a thread, a queued deleteLater() of any
  // Transceiver (or wrapper) on that thread is held back and posted again
  // when the last one is gone. Use it around a nested event loop whose
  // callers still use the object.
  class DeferredDeleteHold
  {
  public:
    DeferredDeleteHold ();
    ~DeferredDeleteHold ();
    // Deletes held back so far on this thread (diagnostics and tests).
    static unsigned long long held_count ();
    DeferredDeleteHold (DeferredDeleteHold const&) = delete;
    DeferredDeleteHold& operator = (DeferredDeleteHold const&) = delete;
  };

  enum MODE {UNK, CW, CW_R, USB, LSB, FSK, FSK_R, DIG_U, DIG_L, AM, FM, DIG_FM};
  Q_ENUM (MODE)

  // Applied permits command completion when receive-mode readback is unavailable.
  enum class ModeStatusKind { Preparing, Observed, Applied, Unavailable };
  struct ModeStatus
  {
    MODE mode {UNK};
    ModeStatusKind kind {ModeStatusKind::Observed};
  };

  //
  // Aggregation of all of the rig and PTT state accessible via this
  // interface.
  //
  class TransceiverState
  {
  public:
    TransceiverState ()
      : online_ {false}
      , rx_frequency_ {0}
      , tx_frequency_ {0}
      , mode_ {UNK}
      , split_ {Split::unknown}
      , ptt_ {false}
      , audio_ {false}
      , tx_audio_ {false}
      , tune_ {false}
      , quick_ {false}
      , period_ {120.0}
      , blocksize_ {3456}
      , rx_antenna_ {0}
      , iq_center_ {0.0}
      , iq_attenuation_ {0}
      , tx_antenna_ {0}
      ,	spread_ {0.0}
      ,	nsym_ {79}
      , volume_ {0}
      , txvolume_(0)
      , level_ {0}
      , power_ {0}
      , swr_ {0}
    {
    }

    bool online () const {return online_;}
    Frequency frequency () const {return rx_frequency_;}
    Frequency tx_frequency () const {return tx_frequency_;}
    bool restore_partial_split () const {return restore_partial_split_;}
    bool rx_frequency_command () const {return rx_frequency_command_;}
    bool tx_frequency_command () const {return tx_frequency_command_;}
    RigFrequency::Request const& frequency_request (RigFrequency::Path path) const
    { return frequency_requests_[path == RigFrequency::Path::Tx]; }
    bool split_known () const {return Split::unknown != split_;}
    bool split () const {return Split::on == split_;}
    MODE mode () const {return mode_;}
    MODE tx_mode () const {return tx_mode_ == UNK ? mode_ : tx_mode_;}
    // CW wants the rig's CW mode on the Rx VFO while the Tx VFO stays in a
    // data mode. UNK means both VFOs take mode ().
    MODE rx_mode () const {return rx_mode_ == UNK ? mode_ : rx_mode_;}
    bool rx_mode_differs () const {return rx_mode_ != UNK && rx_mode_ != mode_;}
    bool ptt () const {return ptt_;}
    bool audio () const {return audio_;}
    bool tx_audio () const {return tx_audio_;}
    bool tune () const {return tune_;}
    bool quick () const {return quick_;}
    double period () const {return period_;}
    ReceivePolicy receive_policy () const { return receive_policy_; }
    quint64 receive_context () const { return receive_context_; }
    qint32 blocksize () const {return blocksize_;}
    // Receive antenna of a radio IQ slice, 1 up (Hamlib RIG_ANT_1 ...); 0 leaves it as it is.
    int rx_antenna () const {return rx_antenna_;}
    // RF frequency in Hz that the radio IQ stream is kept centered on, wherever the dial goes; the
    // application replaces it by the dial's frequency when the dial would leave the stream. 0 centers
    // the stream on the dial.
    double iq_center () const {return iq_center_;}
    // Attenuation in dB (0 to 90) applied to the audio made from the radio IQ stream; 0 leaves it as it is.
    int iq_attenuation () const {return iq_attenuation_;}
    // Transmit antenna of a radio IQ slice, 1 up as above; 0 leaves it as it is. Set only by an
    // explicit operator choice, never as a side effect of the receive antenna.
    int tx_antenna () const {return tx_antenna_;}
    unsigned symbolslength () const {return tx_request_.symbols_length;}
    double framespersymbol () const {return tx_request_.frames_per_symbol;}
    double trfrequency () const {return tx_request_.frequency_hz;}
    double tonespacing () const {return tx_request_.tone_spacing;}
    bool synchronize () const {return tx_request_.synchronize;}
    double dbsnr () const {return tx_request_.snr_db;}
    double trperiod () const {return tx_request_.tr_period_s;}
    double spread () const {return spread_;}
    int nsym () const {return nsym_;}
    qreal volume () const {return volume_;}
    qreal txvolume () const {return txvolume_;}
    int level () const {return level_;}
    unsigned int power () const {return power_;}
    unsigned int swr () const {return swr_;}
    RigFrequency::Ranges const& tuning_ranges () const {return tuning_ranges_;}
    QString jtmode () const {return tx_request_.mode;}  //w3sz tci
    bool fastmode () const {return tx_request_.fast_mode;}  //w3sz tci
    TxEvidence::TxSessionId tx_session_id () const {return tx_request_.session_id;}
    TxEvidence::TxGeneration tx_generation () const {return tx_request_.generation;}
    TxEvidence::TxRequest const& tx_request () const {return tx_request_;}

    void online (bool state) {online_ = state;}
    void frequency (Frequency f) {rx_frequency_ = f;}
    void tx_frequency (Frequency f) {tx_frequency_ = f;}
    void restore_partial_split (bool restore) {restore_partial_split_ = restore;}
    void rx_frequency_command (bool state) {rx_frequency_command_ = state;}
    void tx_frequency_command (bool state) {tx_frequency_command_ = state;}
    void frequency_request (RigFrequency::Request const& request)
    { frequency_requests_[request.path == RigFrequency::Path::Tx] = request; }
    void frequency_request (RigFrequency::Path slot, RigFrequency::Request const& request)
    { frequency_requests_[slot == RigFrequency::Path::Tx] = request; }
    void split (bool state) {split_ = state ? Split::on : Split::off;}
    void mode (MODE m) {mode_ = m;}
    void tx_mode (MODE m) {tx_mode_ = m;}
    void rx_mode (MODE m) {rx_mode_ = m;}
    void ptt (bool state) {ptt_ = state;}
    void audio (bool state) {audio_ = state;}
    void tx_audio (bool state) {tx_audio_ = state;}
    void tune (bool state) {tune_ = state;}
    void quick (bool state) {quick_ = state;}
    void period (double period) {period_ = period;}
    void receive_policy (ReceivePolicy policy) { receive_policy_ = policy; }
    void receive_context (quint64 context) { receive_context_ = context; }
    void blocksize (qint32 blocksize) {blocksize_ = blocksize;}
    void rx_antenna (int antenna) {rx_antenna_ = antenna;}
    void iq_center (double hz) {iq_center_ = hz;}
    void iq_attenuation (int db) {iq_attenuation_ = db;}
    void tx_antenna (int antenna) {tx_antenna_ = antenna;}
    void symbolslength (unsigned symbolslength) {tx_request_.symbols_length = symbolslength;}
    void framespersymbol (double framespersymbol) {tx_request_.frames_per_symbol = framespersymbol;}
    void trfrequency (double trfrequency) {tx_request_.frequency_hz = trfrequency;}
    void tonespacing (double tonespacing) {tx_request_.tone_spacing = tonespacing;}
    void synchronize (bool synchronize) {tx_request_.synchronize = synchronize;}
    void dbsnr (double dbsnr) {tx_request_.snr_db = dbsnr;}
    void trperiod (double trperiod) {tx_request_.tr_period_s = trperiod;}
    void spread (double spread) {spread_ = spread;}
    void nsym (int nsym) {nsym_ = nsym;}
    void volume (qreal volume) {volume_ = volume;}
    void txvolume (qreal txvolume) {txvolume_ = txvolume;}
    void level (int strength) {level_ = strength;}
    void power (unsigned int mwpower) {power_ = mwpower;}
    void swr (unsigned int mswr) {swr_ = mswr;}
    void tuning_ranges (RigFrequency::Ranges const& ranges) {tuning_ranges_ = ranges;}
    void jtmode(QString jtmode) {tx_request_.mode = jtmode;}  //w3sz tci
    void fastmode(bool fastmode) {tx_request_.fast_mode = fastmode;}  //w3sz tci
    void tx_session_id (TxEvidence::TxSessionId value) {tx_request_.session_id = value;}
    void tx_generation (TxEvidence::TxGeneration value) {tx_request_.generation = value;}
    void tx_request (TxEvidence::TxRequest const& request) {tx_request_ = request;}

  private:
    bool online_;
    Frequency rx_frequency_;
    Frequency tx_frequency_;    // 0 means use Rx
    bool rx_frequency_command_ = true;
    bool tx_frequency_command_ = true;
    bool restore_partial_split_ = false;
    RigFrequency::Request frequency_requests_[2];
    MODE mode_;
    MODE tx_mode_ = UNK;
    MODE rx_mode_ = UNK;
    enum class Split {unknown, off, on} split_;
    bool ptt_;
    bool audio_;
    bool tx_audio_;
    bool tune_;
    bool quick_;
    double period_;
    ReceivePolicy receive_policy_ = ReceivePolicy::Timed;
    quint64 receive_context_ = 0;
    qint32 blocksize_;
    int rx_antenna_;
    double iq_center_;
    int iq_attenuation_;
    int tx_antenna_;
    TxEvidence::TxRequest tx_request_;
    double spread_;
    int nsym_;
    qreal volume_;
    qreal txvolume_;
    int level_;
    unsigned int power_;
    unsigned int swr_;
    RigFrequency::Ranges tuning_ranges_;  // empty when the backend does not report them

    // Don't forget to update the debug print and != operator if you
    // add more members here

    friend QDebug operator << (QDebug, TransceiverState const&);
    friend bool differs_except_meters (TransceiverState const&, TransceiverState const&);
    friend bool operator != (TransceiverState const&, TransceiverState const&);
    friend std::ostream& operator << (std::ostream&, Transceiver::TransceiverState const&);
  };

  //
  // The following  slots and signals are  expected to all run  in the
  // same thread which  is not necessarily the main GUI  thread. It is
  // up  to  the client  of  the  Transceiver  class to  organise  the
  // allocation to a thread and the lifetime of the object instances.
  //

  // Apply  state changes  to the  rig. The  sequence_number parameter
  // will  be included  in  any status  updates  generated after  this
  // transaction  is processed.  The sequence  number may  be used  to
  // ignore any status  updates until the results  of this transaction
  // have been processed thus avoiding any unwanted "ping-pong" due to
  // signals crossing in transit.
  Q_SLOT virtual void set (Transceiver::TransceiverState const&,
                           unsigned sequence_number) noexcept = 0;

  // Connect and disconnect.
  Q_SLOT virtual void start (unsigned sequence_number) noexcept = 0;
  Q_SLOT virtual void stop () noexcept = 0;
    Q_SLOT virtual void enqueue_jtty_pcm (QByteArray const&, TxAudioQueueEpoch, qint64) noexcept {}
    Q_SLOT virtual void clear_jtty_pcm (TxAudioQueueEpoch) noexcept {}

  //
  // asynchronous status updates
  //

  // 0 - 1Hz
  // 1 - 10Hz rounded
  // -1 - 10Hz truncated
  // 2 - 20Hz rounded
  // -2 - 20Hz truncated
  // 3 - 100Hz rounded
  // -3 - 100Hz truncated
  Q_SIGNAL void resolution (int);

  // rig audio data transfer w3sz tci
  Q_SIGNAL void tciframeswritten (qint64);
  Q_SIGNAL void receiveAudio (ReceiveAudio);
  Q_SIGNAL void continuousAudioAvailable (JttyReceiveMailboxPtr);
  Q_SIGNAL void continuousReceptionStopped (JttyReceiveMailboxPtr);
  Q_SIGNAL void continuousReceiveDrained (quint64 requestId, JttyReceiveMailboxPtr);
  Q_SLOT virtual void requestContinuousReceiveDrain (quint64 requestId)
  { Q_EMIT continuousReceiveDrained (requestId, {}); }
  Q_SLOT virtual void receive_discontinuity (JttyReceiveReason) {}
  Q_SLOT virtual void receive_stop_reason (JttyReceiveReason) {}

  // rig audio data transfer  w3sz tci
  Q_SIGNAL void tci_mod_active (bool);

  // A condition the operator should know about that stops or degrades
  // receive audio from the radio, or refuses a transmission (shown in the
  // status bar).
  Q_SIGNAL void receiveStatus (QString const& message);

  // The radio refused a key-down; nothing is transmitting. The application
  // ends the transmission it believes is under way.
  Q_SIGNAL void keyDownRefused ();

  // The radio has no command to start its antenna tuner; nothing was sent.
  Q_SIGNAL void tunerUnavailable ();

  // The radio answered the command to start its antenna tuner with a refusal.
  Q_SIGNAL void tunerRefused ();

  // The receive and transmit antenna ports the radio reports for the slice, 1 up (0 unknown).
  Q_SIGNAL void antennasReported (int rx, int tx);

  // Wideband spectrum of a radio IQ stream (see IqWaterfall).
  Q_SIGNAL void iqSpectrum (IqSpectrumRow const& row);

  // Diagnostics only: source commitment and TCI protocol-send progress.
  Q_SIGNAL void txSourceCommitted (TxEvidence::TxStartSnapshot);
  Q_SIGNAL void rawTxPlayoutSnapshot (TxEvidence::TxRawPlayoutSnapshot);

  Q_SIGNAL void jtty_drained (TxAudioQueueDrainState drain);
  Q_SIGNAL void jtty_progress (TxAudioQueueProgress progress);
  Q_SIGNAL void jtty_enqueue_accepted (qint64 enqueueId, qint64 sampleCount,
                                       TxAudioQueueProgress progress);
  Q_SIGNAL void jtty_enqueue_failed (TxAudioQueueEpoch epoch, qint64 enqueueId,
                                     TxAudioQueueEnqueueFailure failure);

  // rig state changed
  Q_SIGNAL void update (Transceiver::TransceiverState const&,
                        unsigned sequence_number) const;
  Q_SIGNAL void frequency_result (RigFrequency::Result const&) const;
  Q_SIGNAL void frequency_observation (RigFrequency::Evidence const&) const;
  Q_SIGNAL void mode_status (Transceiver::ModeStatus const&, unsigned sequence_number) const;
  // something went wrong - not recoverable, start new instance
  Q_SIGNAL void failure (QString const& reason) const;

  // Ready to be destroyed.
  Q_SIGNAL void finished () const;

protected:
  bool event (QEvent *) override;

private:
  logger_type mutable * logger_;
};

Q_DECLARE_METATYPE (Transceiver::TransceiverState);
Q_DECLARE_METATYPE (Transceiver::ModeStatus);
Q_DECLARE_METATYPE (IqSpectrumRow);

#if !defined (QT_NO_DEBUG_STREAM)
QDebug operator << (QDebug, Transceiver::TransceiverState const&);
#endif

std::ostream& operator << (std::ostream&, Transceiver::MODE);
std::ostream& operator << (std::ostream&, Transceiver::TransceiverState const&);

ENUM_QDATASTREAM_OPS_DECL (Transceiver, MODE);
ENUM_CONVERSION_OPS_DECL (Transceiver, MODE);

bool operator != (Transceiver::TransceiverState const&, Transceiver::TransceiverState const&);
bool operator == (Transceiver::TransceiverState const&, Transceiver::TransceiverState const&);

#endif
