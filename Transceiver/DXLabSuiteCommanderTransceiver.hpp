#ifndef DX_LAB_SUITE_COMMANDER_TRANSCEIVER_HPP__
#define DX_LAB_SUITE_COMMANDER_TRANSCEIVER_HPP__

#include <memory>

#include <QByteArray>
#include <QDeadlineTimer>

#include "TransceiverFactory.hpp"
#include "PollingTransceiver.hpp"

class QTcpSocket;
class QString;

//
// DX Lab Suite Commander Interface
//
// Implemented as a Transceiver decorator  because we may want the PTT
// services of another Transceiver  type such as the HamlibTransceiver
// which can  be enabled by wrapping  a HamlibTransceiver instantiated
// as a "Hamlib Dummy" transceiver in the Transceiver factory method.
//
class DXLabSuiteCommanderTransceiver final
  : public PollingTransceiver
{
  Q_OBJECT;                     // for translation context

public:
  static constexpr qint64 max_reply_bytes {64 * 1024};
  static constexpr int socket_wait_ms {30000};
  static constexpr unsigned max_reply_timeouts {4};
  static constexpr unsigned commander_stabilize_polls {10};
  static constexpr int commander_mode_stabilize_ms {5000};

  enum class ReplyReadStatus
  {
    Ok,
    ReadError,
    Timeout,
    Malformed,
    TooLarge
  };

  struct ReplyReadResult
  {
    ReplyReadStatus status {ReplyReadStatus::Ok};
    QByteArray payload;
  };

  static ReplyReadResult read_bounded_reply (QTcpSocket * socket,
                                             qint64 max_bytes = max_reply_bytes,
                                             int wait_timeout_ms = socket_wait_ms,
                                             unsigned max_timeouts = max_reply_timeouts,
                                             QDeadlineTimer deadline = QDeadlineTimer::Forever);

  static void register_transceivers (logger_type *, TransceiverFactory::Transceivers *, unsigned id);

  // takes ownership of wrapped Transceiver
  explicit DXLabSuiteCommanderTransceiver (logger_type *, std::unique_ptr<TransceiverBase> wrapped,
                                           QString const& address, bool use_for_ptt,
                                           int poll_interval, QObject * parent = nullptr);

protected:
  int do_start () override;
  void do_stop () override;
  void do_frequency (Frequency, MODE, bool no_ignore) override;
  void do_tx_frequency (Frequency, MODE, bool no_ignore) override;
  void do_mode (MODE) override;
  void do_ptt (bool on) override;

  void do_poll () override;
  bool frequency_readback_expected (RigFrequency::Path, Frequency) const override;
  unsigned frequency_stabilize_polls () const override;
  int mode_stabilize_ms () const override;

private:
  void send_frequency (Frequency, QDeadlineTimer = QDeadlineTimer::Forever);
  Frequency query_frequency (QDeadlineTimer = QDeadlineTimer::Forever);
  void poll_state (Frequency);
  MODE query_mode ();
  void simple_command (QString const&, QDeadlineTimer = QDeadlineTimer::Forever);
  QString command_with_reply (QString const&, QDeadlineTimer = QDeadlineTimer::Forever);
  bool write_to_port (QString const&, QDeadlineTimer);
  QString frequency_to_string (Frequency) const;
  Frequency string_to_frequency (QString) const;

  std::unique_ptr<TransceiverBase> wrapped_; // may be null
  bool use_for_ptt_;
  QString server_;
  QTcpSocket * commander_;
  QLocale locale_;
};

#endif
