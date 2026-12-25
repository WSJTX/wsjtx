#include "DXLabSuiteCommanderTransceiver.hpp"

#include <QTcpSocket>
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QLocale>
#include <QThread>

#include "qt_helpers.hpp"
#include "Network/NetworkServerLookup.hpp"

#include "moc_DXLabSuiteCommanderTransceiver.cpp"

namespace
{
  char const * const commander_transceiver_name {"DX Lab Suite Commander"};

  QString map_mode (Transceiver::MODE mode)
  {
    switch (mode)
      {
      case Transceiver::AM: return "AM";
      case Transceiver::CW: return "CW";
      case Transceiver::CW_R: return "CW-R";
      case Transceiver::USB: return "USB";
      case Transceiver::LSB: return "LSB";
      case Transceiver::FSK: return "RTTY";
      case Transceiver::FSK_R: return "RTTY-R";
      case Transceiver::DIG_L: return "DATA-L";
      case Transceiver::DIG_U: return "DATA-U";
      case Transceiver::FM:
      case Transceiver::DIG_FM:
        return "FM";
      default: break;
      }
    return "USB";
  }

  enum class FrameStatus
  {
    Incomplete,
    Complete,
    Malformed,
    TooLarge
  };

  FrameStatus inspect_reply (QByteArray const& buffer, qint64 max_bytes)
  {
    if (buffer.isEmpty ())
      {
        return FrameStatus::Incomplete;
      }
    if ('<' != buffer.at (0))
      {
        return FrameStatus::Malformed;
      }

    auto const size = static_cast<qint64> (buffer.size ());
    auto const close = buffer.indexOf ('>');
    if (close < 0 || close >= max_bytes)
      {
        return size >= max_bytes ? FrameStatus::TooLarge : FrameStatus::Incomplete;
      }

    auto const colon = buffer.indexOf (':');
    if (colon <= 1 || colon >= close)
      {
        return FrameStatus::Malformed;
      }

    auto const digits_start = colon + 1;
    if (digits_start == close)
      {
        return FrameStatus::Malformed;
      }

    qint64 payload_length {0};
    for (auto i = digits_start; i < close; ++i)
      {
        char const ch = buffer.at (i);
        if (ch < '0' || ch > '9')
          {
            return FrameStatus::Malformed;
          }
        auto const digit = static_cast<qint64> (ch - '0');
        if (digit > max_bytes || payload_length > (max_bytes - digit) / 10)
          {
            return FrameStatus::TooLarge;
          }
        payload_length = payload_length * 10 + digit;
      }

    auto const header_length = static_cast<qint64> (close) + 1;
    if (size > max_bytes || payload_length > max_bytes - header_length)
      {
        return FrameStatus::TooLarge;
      }

    auto const expected_total = header_length + payload_length;
    return size < expected_total
      ? FrameStatus::Incomplete
      : FrameStatus::Complete;
  }
}

auto DXLabSuiteCommanderTransceiver::read_bounded_reply (QTcpSocket * socket,
                                                         qint64 max_bytes,
                                                         int wait_timeout_ms,
                                                         unsigned max_timeouts,
                                                         QDeadlineTimer deadline) -> ReplyReadResult
{
  if (!socket)
    {
      return {ReplyReadStatus::ReadError, {}};
    }
  if (max_bytes < 0)
    {
      socket->abort ();
      return {ReplyReadStatus::TooLarge, {}};
    }

  QByteArray buffer;
  unsigned timeouts_remaining {max_timeouts};

  for (;;)
    {
      // waitForReadyRead appears to be unreliable on Windows, occasionally
      // timing out when data is waiting, so retry on SocketTimeoutError up
      // to max_timeouts times per reply.
      while (!socket->bytesAvailable ())
        {
          if (QAbstractSocket::ConnectedState != socket->state ())
            {
              return {ReplyReadStatus::ReadError, {}};
            }

          auto const remaining = deadline.remainingTime ();
          if (!remaining) return {ReplyReadStatus::Timeout, {}};
          int const wait_ms = remaining >= 0 && (wait_timeout_ms < 0 || remaining < wait_timeout_ms)
            ? int (remaining) : wait_timeout_ms;
          if (socket->waitForReadyRead (wait_ms))
            {
              if (socket->bytesAvailable () > 0)
                {
                  break;
                }
              if (QAbstractSocket::ConnectedState != socket->state ())
                {
                  return {ReplyReadStatus::ReadError, {}};
                }
            }
          else if (QAbstractSocket::SocketTimeoutError != socket->error ())
            {
              return {ReplyReadStatus::ReadError, {}};
            }

          if (timeouts_remaining <= 1 || deadline.hasExpired ())
            {
              return {ReplyReadStatus::Timeout, {}};
            }
          --timeouts_remaining;
        }

      while (auto const available = socket->bytesAvailable ())
        {
          auto const remaining = max_bytes - static_cast<qint64> (buffer.size ());
          auto const chunk = socket->read (available > remaining ? remaining + 1 : available);
          if (chunk.isEmpty ())
            {
              return {ReplyReadStatus::ReadError, {}};
            }
          buffer.append (chunk);
          if (static_cast<qint64> (buffer.size ()) > max_bytes)
            {
              break;
            }
        }

      // A complete reply may already be buffered when a blocking wait returns late.
      if (deadline.hasExpired ()) return {ReplyReadStatus::Timeout, {}};
      switch (inspect_reply (buffer, max_bytes))
        {
        case FrameStatus::TooLarge:
          socket->abort ();
          return {ReplyReadStatus::TooLarge, {}};

        case FrameStatus::Malformed:
          socket->abort ();
          return {ReplyReadStatus::Malformed, {}};

        case FrameStatus::Complete:
          return {ReplyReadStatus::Ok, buffer};

        case FrameStatus::Incomplete:
          // Fragments share two seconds from the first byte, capped by the operation deadline.
          if (deadline.isForever () || deadline.remainingTime () > 2000)
            deadline.setRemainingTime (2000, Qt::PreciseTimer);
          break;
        }
    }
}

void DXLabSuiteCommanderTransceiver::register_transceivers (logger_type * /*logger*/,
                                                            TransceiverFactory::Transceivers * registry,
                                                            unsigned id)
{
  (*registry)[commander_transceiver_name] = TransceiverFactory::Capabilities {id, TransceiverFactory::Capabilities::network, true};
}

DXLabSuiteCommanderTransceiver::DXLabSuiteCommanderTransceiver (logger_type * logger,
                                                                std::unique_ptr<TransceiverBase> wrapped,
                                                                QString const& address, bool use_for_ptt,
                                                                int poll_interval, QObject * parent)
  : PollingTransceiver {logger, poll_interval, parent}
  , wrapped_ {std::move (wrapped)}
  , use_for_ptt_ {use_for_ptt}
  , server_ {address}
  , commander_ {nullptr}
{
}

int DXLabSuiteCommanderTransceiver::do_start ()
{
  CAT_TRACE ("starting");
  if (wrapped_) wrapped_->start (0);

  auto server_details = network_server_lookup (server_, 52002u, QHostAddress::LocalHost, QAbstractSocket::IPv4Protocol);

  if (!commander_)
    {
      commander_ = new QTcpSocket {this}; // QObject takes ownership
    }

  commander_->setReadBufferSize (max_reply_bytes + 1);
  commander_->connectToHost (std::get<0> (server_details), std::get<1> (server_details));
  if (!commander_->waitForConnected ())
    {
      CAT_ERROR ("failed to connect" << commander_->errorString ());
      throw error {tr ("Failed to connect to DX Lab Suite Commander\n") + commander_->errorString ()};
    }

  // sleeps here are to ensure Commander has actually queried the rig
  // rather than returning cached data which maybe stale or simply
  // read backs of not yet committed values, the 2s delays are
  // arbitrary but hopefully enough as the actual time required is rig
  // and Commander setting dependent
  int resolution {0};
  QThread::msleep (2000);
  auto reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
  if (0 == reply.indexOf ("<CmdFreq:"))
    {
      auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
      if (f && !(f % 10))
        {
          auto test_frequency = f - f % 100 + 55;
          auto f_string = frequency_to_string (test_frequency);
          auto params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
          simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
          QThread::msleep (2000);
          reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
          if (0 == reply.indexOf ("<CmdFreq:"))
            {
              auto new_frequency = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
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
                  f_string = frequency_to_string (test_frequency);
                  params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
                  simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
                  QThread::msleep (2000);
                  reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
                  new_frequency = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
                  if (9 == static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
                    {
                      resolution = 2;   // 20Hz rounded
                    }
                }
              f_string = frequency_to_string (f);
              params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
              simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
            }
        }
    }
  else
    {
      CAT_ERROR ("get frequency unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly reading frequency: ") + reply};
    }

  do_poll ();
  return resolution;
}

void DXLabSuiteCommanderTransceiver::do_stop ()
{
  if (commander_)
    {
      commander_->close ();
      delete commander_, commander_ = nullptr;
    }

  if (wrapped_) wrapped_->stop ();
  CAT_TRACE ("stopped");
}

void DXLabSuiteCommanderTransceiver::do_ptt (bool on)
{
  CAT_TRACE (on << ' ' << state ());
  if (use_for_ptt_)
    {
      // Include socket waits and retries. Shutdown gets its own deadline to send CmdRX.
      QDeadlineTimer const deadline {1000, Qt::PreciseTimer};
      simple_command (on ? "<command:5>CmdTX<parameters:0>" : "<command:5>CmdRX<parameters:0>", deadline);

      while (!deadline.hasExpired ())
        {
          auto reply = command_with_reply ("<command:9>CmdSendTx<parameters:0>", deadline);
          if (0 == reply.indexOf ("<CmdTX:"))
            {
              auto state = reply.mid (reply.indexOf ('>') + 1);
              if ("ON" != state && "OFF" != state)
                {
                  CAT_ERROR ("unexpected TX state" << state);
                  throw error {tr ("DX Lab Suite Commander sent an unrecognised TX state: ") + state};
                }
              if (deadline.hasExpired ()) break;
              if (on == ("ON" == state))
                {
                  update_PTT (on);
                  return;
                }
            }
          else
            {
              CAT_ERROR ("get TX unexpected response" << reply);
              throw error {tr ("DX Lab Suite Commander didn't respond correctly polling TX status: ") + reply};
            }
          if (deadline.remainingTime () <= 10) break;
          QThread::msleep (10); // limit the status query rate
        }
      CAT_ERROR ("rig failed to respond to PTT: " << on);
      throw error {tr ("Transceiver did not respond to PTT On/Off quickly enough; \n"
                       "reduce DX Lab Suite Commander's 'Command Interval' setting \n"
                       "or contact DXLab support at DXLab@groups.io.")};
    }
  else
    {
      Q_ASSERT (wrapped_);
      TransceiverState new_state {wrapped_->state ()};
      new_state.ptt (on);
      wrapped_->set (new_state, 0);
      update_PTT (on);
    }
}

bool DXLabSuiteCommanderTransceiver::frequency_readback_expected (RigFrequency::Path path, Frequency target) const
{
  return !state ().ptt () && (path == RigFrequency::Path::Rx || target);
}

unsigned DXLabSuiteCommanderTransceiver::frequency_stabilize_polls () const
{
  // Commander queues writes onto its own serial polling loop and serves
  // cached state until it re-queries the rig, which can exceed 1.5 s.
  return commander_stabilize_polls;
}

int DXLabSuiteCommanderTransceiver::mode_stabilize_ms () const
{
  return commander_mode_stabilize_ms;
}

void DXLabSuiteCommanderTransceiver::do_frequency (Frequency f, MODE m, bool /*no_ignore*/)
{
  CAT_TRACE (f << ' ' << state ());
  auto f_string = frequency_to_string (f);
  if (UNK != m && (!ptt_request_pending () || m != state ().mode ()))
    {
      auto m_string = map_mode (m);
      auto params =  ("<xcvrfreq:%1>" + f_string + "<xcvrmode:%2>" + m_string + "<preservesplitanddual:1>Y").arg (f_string.size ()).arg (m_string.size ());
      simple_command (("<command:14>CmdSetFreqMode<parameters:%1>" + params).arg (params.size ()));
    }
  else
    {
      auto params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
      simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
    }
  if (UNK != m) update_mode (m);
  update_rx_frequency (f);
}

void DXLabSuiteCommanderTransceiver::do_tx_frequency (Frequency tx, MODE mode, bool /*no_ignore*/)
{
  CAT_TRACE (tx << ' ' << state ());
  if (tx)
    {
      auto f_string = frequency_to_string (tx);
      auto params = ("<xcvrfreq:%1>" + f_string + "<SuppressDual:1>Y").arg (f_string.size ());
      if (UNK == mode)
        {
          params += "<SuppressModeChange:1>Y";
        }
      simple_command (("<command:11>CmdQSXSplit<parameters:%1>" + params).arg (params.size ()));
    }
  else
    {
      simple_command ("<command:8>CmdSplit<parameters:8><1:3>off");
    }
  update_split (tx);
  update_other_frequency (tx);
}

void DXLabSuiteCommanderTransceiver::do_mode (MODE m)
{
  CAT_TRACE (m << ' ' << state ());
  auto m_string = map_mode (m);
  auto params =  ("<1:%1>" + m_string).arg (m_string.size ());
  simple_command (("<command:10>CmdSetMode<parameters:%1>" + params).arg (params.size ()));
  update_mode (m);
}

void DXLabSuiteCommanderTransceiver::do_poll ()
{
  auto reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
  if (0 == reply.indexOf ("<CmdFreq:"))
    {
      auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
      // Commander reports .000 until it knows the dial, and is unreliable during TX.
      if (!state ().ptt ())
        {
          if (f) update_rx_frequency (f);
          else invalidate_frequency_readback (RigFrequency::Path::Rx);
        }
    }
  else
    {
      CAT_ERROR ("get frequency unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling frequency: ") + reply};
    }

  reply = command_with_reply ("<command:12>CmdSendSplit<parameters:0>");
  if (0 == reply.indexOf ("<CmdSplit:"))
    {
      auto split = reply.mid (reply.indexOf ('>') + 1);
      if ("ON" == split)
        {
          update_split (true);
        }
      else if ("OFF" == split)
        {
          update_split (false);
        }
      else
        {
          CAT_ERROR ("unexpected split state" << split);
          throw error {tr ("DX Lab Suite Commander sent an unrecognised split state: ") + split};
        }
    }
  else
    {
      CAT_ERROR ("get split mode unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling split status: ") + reply};
    }

  if (state ().split ())
    {
      reply = command_with_reply ("<command:12>CmdGetTXFreq<parameters:0>");
      if (0 == reply.indexOf ("<CmdTXFreq:"))
        {
          auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
          if (!state ().ptt ())
            {
              if (f) update_other_frequency (f);
              else invalidate_frequency_readback (RigFrequency::Path::Tx);
            }
        }
      else
        {
          CAT_ERROR ("get tx frequency unexpected response" << reply);
          throw error {tr ("DX Lab Suite Commander didn't respond correctly polling TX frequency: ") + reply};
        }
    }

  confirm_mode_readback (query_mode ());
}

auto DXLabSuiteCommanderTransceiver::query_mode () -> MODE
{
  MODE m {UNK};
  auto reply = command_with_reply ("<command:11>CmdSendMode<parameters:0>");
  if (0 == reply.indexOf ("<CmdMode:"))
    {
      auto mode = reply.mid (reply.indexOf ('>') + 1);
      // CmdMode:0 clears the cached mode without confirming a pending mode change.
      if (mode.isEmpty ()) return UNK;
      if ("AM" == mode)
        {
          m = AM;
        }
      else if ("CW" == mode)
        {
          m = CW;
        }
      else if ("CW-R" == mode)
        {
          m = CW_R;
        }
      else if ("FM" == mode || "WBFM" == mode)
        {
          m = FM;
        }
      else if ("LSB" == mode)
        {
          m = LSB;
        }
      else if ("USB" == mode)
        {
          m = USB;
        }
      else if ("RTTY" == mode)
        {
          m = FSK;
        }
      else if ("RTTY-R" == mode)
        {
          m = FSK_R;
        }
      else if ("PKT" == mode || "DATA-L" == mode || "Data-L" == mode || "DIGL" == mode)
        {
          m = DIG_L;
        }
      else if ("PKT-R" == mode || "DATA-U" == mode || "Data-U" == mode || "DIGU" == mode)
        {
          m = DIG_U;
        }
      else
        {
          CAT_ERROR ("unexpected mode name" << mode);
          throw error {tr ("DX Lab Suite Commander sent an unrecognised mode: \"") + mode + '"'};
        }
    }
  else
    {
      CAT_ERROR ("unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling mode: ") + reply};
    }
  return m;
}

void DXLabSuiteCommanderTransceiver::simple_command (QString const& cmd, QDeadlineTimer deadline)
{
  if (!commander_) return;

  CAT_TRACE (cmd);

  if (!write_to_port (cmd, deadline))
    {
      CAT_ERROR ("failed:" << commander_->errorString ());
      throw error {tr ("DX Lab Suite Commander send command failed\n") + commander_->errorString ()};
    }
}

QString DXLabSuiteCommanderTransceiver::command_with_reply (QString const& cmd, QDeadlineTimer deadline)
{
  if (!commander_) return QString {};

  if (!write_to_port (cmd, deadline))
    {
      CAT_ERROR ("failed to send command:" << commander_->errorString ());
      throw error {
        tr ("DX Lab Suite Commander send command failed \"%1\": %2\n")
          .arg (cmd)
          .arg (commander_->errorString ())
          };
    }

  auto const reply = read_bounded_reply (commander_, max_reply_bytes, socket_wait_ms, max_reply_timeouts, deadline);
  switch (reply.status)
    {
    case ReplyReadStatus::Ok:
      break;

    case ReplyReadStatus::ReadError:
      CAT_ERROR (cmd << "failed to read reply:" << commander_->errorString ());
      throw error {
        tr ("DX Lab Suite Commander send command \"%1\" read reply failed: %2\n")
          .arg (cmd)
          .arg (commander_->errorString ())
        };

    case ReplyReadStatus::Timeout:
      CAT_ERROR (cmd << "timed out waiting for reply");
      throw error {
        tr ("Timed out waiting for DX Lab Suite Commander to reply to \"%1\"")
          .arg (cmd)
        };

    case ReplyReadStatus::Malformed:
      CAT_ERROR (cmd << "received a malformed reply");
      throw error {
        tr ("DX Lab Suite Commander sent a malformed reply to command \"%1\"")
          .arg (cmd)
        };

    case ReplyReadStatus::TooLarge:
      CAT_ERROR (cmd << " reply exceeded " << max_reply_bytes << " bytes");
      throw error {
        tr ("DX Lab Suite Commander reply to command \"%1\" exceeded %2 bytes")
          .arg (cmd)
          .arg (max_reply_bytes)
        };
    }

  auto result = QString::fromUtf8 (reply.payload);
  if (!result.isEmpty ())
    {
      CAT_TRACE (cmd << " -> " << result);
      return result;
    }
  return {};
}

bool DXLabSuiteCommanderTransceiver::write_to_port (QString const& s, QDeadlineTimer deadline)
{
  if (!commander_ || !commander_->isOpen () || QAbstractSocket::ConnectedState != commander_->state ())
    {
      return false;
    }

  auto data = s.toLocal8Bit ();
  auto to_send = data.constData ();
  auto length = data.size ();

  qint64 total_bytes_sent {0};
  while (total_bytes_sent < length)
    {
      if (deadline.hasExpired ()) return false;
      auto bytes_sent = commander_->write (to_send + total_bytes_sent, length - total_bytes_sent);
      auto const wait_ms = deadline.isForever () ? socket_wait_ms : int (deadline.remainingTime ());
      if (bytes_sent <= 0 || !commander_->waitForBytesWritten (wait_ms))
        {
          return false;
        }

      total_bytes_sent += bytes_sent;
    }
  return true;
}

QString DXLabSuiteCommanderTransceiver::frequency_to_string (Frequency f) const
{
  // number is localized and in kHz, avoid floating point translation
  // errors by adding a small number (0.1Hz)
  return QString {"%L1"}.arg (f / 1e3 + 1e-4, 10, 'f', 3);
}

auto DXLabSuiteCommanderTransceiver::string_to_frequency (QString s) const -> Frequency
{
  // temporary hack because Commander is returning invalid UTF-8 bytes
  s.replace (QChar {QChar::ReplacementCharacter}, locale_.groupSeparator ());

  // remove DP - relies on n.nnn kHz format so we can do ulonglong
  // conversion to Hz
  bool ok;

  // auto f = locale_.toDouble (s, &ok); // use when CmdSendFreq and
                                      // CmdSendTxFreq reinstated

  auto f = QLocale::c ().toDouble (s, &ok); // temporary fix

  if (!ok)
    {
      throw error {tr ("DX Lab Suite Commander sent an unrecognized frequency")};
    }
  return (f + 1e-4) * 1e3;
}
