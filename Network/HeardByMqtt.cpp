#include "HeardByMqtt.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSslCipher>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTimer>
#include <QtGlobal>

namespace
{
  quint8 constexpr CONNECT = 1, CONNACK = 2, PUBLISH = 3, SUBACK = 9;
  int constexpr max_packet = 1000000;           // anything larger is garbage

  QByteArray utf8_string (QString const& s)
  {
    auto const b = s.toUtf8 ();
    QByteArray out;
    out.append (char (b.size () >> 8));
    out.append (char (b.size () & 0xff));
    return out + b;
  }

  QString share_key_for (HeardByMqtt::Options const& options, QString const& topic)
  {
    return QStringLiteral ("%1|%2|%3|%4|%5|%6")
      .arg (options.host.trimmed ().toLower ())
      .arg (options.port_in_use ())
      .arg (options.tls ? QLatin1Char ('1') : QLatin1Char ('0'))
      .arg (options.tls_name.trimmed ().toLower (),
            options.status_topic,
            topic);
  }
}

HeardByMqttShare::HeardByMqttShare (QObject * parent)
  : QObject {parent}
{
  clock_.start ();
}

HeardByMqttShare::~HeardByMqttShare ()
{
  auto channels = std::move (channels_);
  channels_.clear ();
  for (auto& [key, ch] : channels)
    {
      for (auto const& sub : ch.subscribers)
        {
          if (sub && sub->shared_channel_ == ch.client.data ())
            {
              sub->finish_shared_check (false);
              if (ch.client) ch.client->disconnect (sub.data ());
              sub->shared_channel_.clear ();
            }
        }
      if (ch.client)
        {
          ch.client->disconnect (this);
          ch.client->stop ();
          delete ch.client.data ();
        }
    }
}

HeardByMqtt * HeardByMqttShare::attach (HeardByMqtt * subscriber, QString const& key,
                                        QString const& topic, QString const& call)
{
  auto it = channels_.find (key);
  bool created = false;
  if (it == channels_.end ())
    {
      Channel ch;
      auto * raw = new HeardByMqtt {subscriber->options (), this};
      ch.client = raw;
      connect (raw, &HeardByMqtt::feed_checked, this, [this, raw] (bool delivering) {
          on_channel_feed_checked (raw, delivering);
        });
      connect (raw, &HeardByMqtt::status_changed, this, [this, raw] (QString const&) {
          on_channel_status_changed (raw);
        });
      it = channels_.emplace (key, std::move (ch)).first;
      created = true;
    }
  if (!it->second.subscribers.contains (subscriber))
    {
      it->second.subscribers.push_back (subscriber);
    }
  auto * client = it->second.client.data ();
  if (created && client)
    {
      client->start (topic, call);
    }
  return client;
}

void HeardByMqttShare::detach (HeardByMqtt * subscriber, HeardByMqtt * client)
{
  for (auto it = channels_.begin (); it != channels_.end (); ++it)
    {
      if (it->second.client.data () != client) continue;
      it->second.subscribers.removeAll (subscriber);
      it->second.subscribers.removeAll (nullptr);
      it->second.checkers.removeAll (subscriber);
      it->second.checkers.removeAll (nullptr);
      if (it->second.subscribers.isEmpty ())
        {
          auto * client_to_close = it->second.client.data ();
          channels_.erase (it);
          if (client_to_close)
            {
              client_to_close->disconnect (this);
              client_to_close->stop ();
              client_to_close->deleteLater ();
            }
        }
      else if (it->second.checkers.isEmpty () && it->second.client && it->second.client->checking ())
        {
          it->second.client->cancel_check ();
        }
      return;
    }
}

void HeardByMqttShare::reconnect_channel (HeardByMqtt * client, int min_gap_ms)
{
  for (auto& [key, ch] : channels_)
    {
      if (ch.client.data () != client) continue;
      auto const now = clock_.elapsed ();
      if (min_gap_ms > 0 && ch.last_reconnect_ms >= 0 && now - ch.last_reconnect_ms < min_gap_ms)
        {
          return;
        }
      ch.last_reconnect_ms = now;
      if (ch.client) ch.client->reconnect ();
      return;
    }
}

void HeardByMqttShare::begin_check (HeardByMqtt * subscriber, HeardByMqtt * client, int window_ms)
{
  for (auto& [key, ch] : channels_)
    {
      if (ch.client.data () != client) continue;
      if (!ch.checkers.contains (subscriber)) ch.checkers.push_back (subscriber);
      if (ch.client)
        {
          // Give the shared check a small slack over the subscriber timer so
          // the subscriber handles its own timeout without triggering a brief
          // re-subscribe on a 1 ms race.
          int const channel_window = window_ms + 50;
          if (!ch.client->checking ()) ch.client->check_feed (channel_window);
          else ch.client->extend_check (channel_window);
        }
      return;
    }
}

void HeardByMqttShare::end_check (HeardByMqtt * subscriber, HeardByMqtt * client)
{
  for (auto& [key, ch] : channels_)
    {
      if (ch.client.data () != client) continue;
      ch.checkers.removeAll (subscriber);
      ch.checkers.removeAll (nullptr);
      if (ch.checkers.isEmpty () && ch.client && ch.client->checking ())
        {
          ch.client->cancel_check ();
        }
      return;
    }
}

void HeardByMqttShare::on_channel_feed_checked (HeardByMqtt * client, bool delivering)
{
  QList<QPointer<HeardByMqtt>> notify;
  for (auto& [key, ch] : channels_)
    {
      if (ch.client.data () != client) continue;
      if (delivering)
        {
          notify = std::move (ch.checkers);
          ch.checkers.clear ();
        }
      else
        {
          // Clean up any dead pointers; remaining active checkers still have
          // their own timers, so keep the underlying check alive if needed.
          ch.checkers.removeAll (nullptr);
          int max_remaining = 0;
          for (auto const& sub : ch.checkers)
            {
              if (sub && sub->checking_ && sub->check_timer_->isActive ())
                max_remaining = qMax (max_remaining, sub->check_timer_->remainingTime ());
            }
          if (max_remaining > 25 && ch.client && ch.client->subscribed ())
            {
              ch.client->check_feed (max_remaining + 50);
            }
          else
            {
              notify = std::move (ch.checkers);
              ch.checkers.clear ();
            }
        }
      break;
    }
  for (auto const& sub : notify)
    {
      if (sub) sub->finish_shared_check (true, delivering);
    }
}

void HeardByMqttShare::on_channel_status_changed (HeardByMqtt * client)
{
  if (!client || client->subscribed ()) return;
  QList<QPointer<HeardByMqtt>> cancel_list;
  for (auto& [key, ch] : channels_)
    {
      if (ch.client.data () != client) continue;
      cancel_list = std::move (ch.checkers);
      ch.checkers.clear ();
      break;
    }
  for (auto const& sub : cancel_list)
    {
      if (sub) sub->finish_shared_check (false);
    }
}

HeardByMqtt::HeardByMqtt (QObject * parent)
  : HeardByMqtt {Options {}, parent}
{
}

HeardByMqtt::HeardByMqtt (Options const& options, QObject * parent)
  : QObject {parent}
  , options_ {options}
  , status_ {tr ("stopped")}
  , phase_timer_ {new QTimer {this}}
  , watchdog_timer_ {new QTimer {this}}
  , retry_timer_ {new QTimer {this}}
  , check_timer_ {new QTimer {this}}
{
  clock_.start ();
  phase_timer_->setSingleShot (true);
  retry_timer_->setSingleShot (true);
  check_timer_->setSingleShot (true);
  connect (check_timer_, &QTimer::timeout, this, [this] {
      cancel_check ();
      Q_EMIT feed_checked (false);
    });
  connect (phase_timer_, &QTimer::timeout, this, [this] {
      switch (state_)
        {
        case State::Connecting: fail (tr ("no connection within %1 s").arg (options_.connect_timeout_ms / 1000.0)); break;
        case State::WaitConnAck: fail (tr ("no CONNACK within %1 s").arg (options_.handshake_timeout_ms / 1000.0)); break;
        case State::WaitSubAck: fail (tr ("no SUBACK within %1 s").arg (options_.handshake_timeout_ms / 1000.0)); break;
        default: break;
        }
    });
  connect (watchdog_timer_, &QTimer::timeout, this, &HeardByMqtt::watchdog);
  connect (retry_timer_, &QTimer::timeout, this, [this] {
      if (!stopping_ && State::Backoff == state_) start_connection ();
    });
}

HeardByMqtt::~HeardByMqtt ()
{
  stop ();
}

// ---- topics, ids, reports and packets ------------------------------------

QString HeardByMqtt::call_in_topic (QString const& call)
{
  return call.trimmed ().toUpper ().replace ('/', '.');
}

QString HeardByMqtt::topic_for_sender (QString const& call)
{
  return "pskr/filter/v2/+/+/" + call_in_topic (call) + "/+/+/+/+/+";
}

QString HeardByMqtt::client_id (QString const& prefix, QString const& call)
{
  auto const c = call_in_topic (call);
  return prefix + (c.isEmpty () ? QString {} : "-" + c)
    + QString {"-%1"}.arg (QRandomGenerator::global ()->generate () & 0xffffff, 6, 16, QChar {'0'});
}

HeardByReport HeardByMqtt::report (QJsonObject const& spot)
{
  HeardByReport r;
  r.sender = spot["sc"].toString ();
  r.sender_grid = spot["sl"].toString ();
  r.receiver = spot["rc"].toString ();
  r.locator = spot["rl"].toString ();
  r.mode = spot["md"].toString ();
  r.frequency = static_cast<quint64> (qMax (0.0, spot["f"].toDouble ()));
  r.snr = spot["rp"].toInt ();
  r.when = static_cast<qint64> (spot["t"].toDouble ());
  if (!r.when) r.when = static_cast<qint64> (spot["rx"].toDouble () / 1000.0);
  if (!r.receiver.isEmpty () && r.when) r.id = HeardByReport::id_of (r.receiver, r.when, r.frequency, r.sender);
  return r;
}

QByteArray HeardByMqtt::encode_length (int n)
{
  QByteArray out;
  do
    {
      quint8 b = n % 128;
      n /= 128;
      if (n) b |= 0x80;
      out.append (char (b));
    }
  while (n);
  return out;
}

HeardByMqtt::Take HeardByMqtt::take_packet (QByteArray const& buf, Packet& out)
{
  if (buf.size () < 2) return Take::NeedMore;
  int mult = 1, value = 0, i = 1;
  for (;;)
    {
      if (i >= buf.size ()) return Take::NeedMore;
      auto const b = static_cast<quint8> (buf[i++]);
      value += (b & 0x7f) * mult;
      if (!(b & 0x80)) break;
      mult *= 128;
      if (mult > 128 * 128 * 128) return Take::Malformed;
    }
  if (value > max_packet) return Take::Malformed;
  if (buf.size () < i + value) return Take::NeedMore;
  out.type = static_cast<quint8> (buf[0]) >> 4;
  out.flags = static_cast<quint8> (buf[0]) & 0x0f;
  out.body = buf.mid (i, value);
  out.used = i + value;
  return Take::Ok;
}

QByteArray HeardByMqtt::connect_packet (QString const& client_id, int keep_alive)
{
  QByteArray body = utf8_string ("MQTT");
  body.append (char (4));                       // protocol level 3.1.1
  body.append (char (2));                       // clean session
  body.append (char (keep_alive >> 8));
  body.append (char (keep_alive & 0xff));
  body += utf8_string (client_id);
  QByteArray p;
  p.append (char (CONNECT << 4));
  return p + encode_length (body.size ()) + body;
}

QByteArray HeardByMqtt::subscribe_packet (quint16 id, QString const& topic)
{
  QByteArray body;
  body.append (char (id >> 8));
  body.append (char (id & 0xff));
  body += utf8_string (topic);
  body.append (char (0));                       // QoS 0
  QByteArray p;
  p.append (char (0x82));                       // SUBSCRIBE, flags 0010
  return p + encode_length (body.size ()) + body;
}

QByteArray HeardByMqtt::unsubscribe_packet (quint16 id, QString const& topic)
{
  QByteArray body;
  body.append (char (id >> 8));
  body.append (char (id & 0xff));
  body += utf8_string (topic);
  QByteArray p;
  p.append (char (0xa2));                       // UNSUBSCRIBE, flags 0010
  return p + encode_length (body.size ()) + body;
}

// ---- control ---------------------------------------------------------------

void HeardByMqtt::set_share (HeardByMqttShare * share)
{
  if (share_ == share) return;
  if (shared_channel_) stop ();
  share_ = share;
}

bool HeardByMqtt::running () const
{
  return shared_channel_ ? shared_channel_->running () : state_ != State::Idle;
}

bool HeardByMqtt::subscribed () const
{
  return shared_channel_ ? shared_channel_->subscribed () : state_ == State::Subscribed;
}

bool HeardByMqtt::in_backoff () const
{
  return shared_channel_ ? shared_channel_->in_backoff () : state_ == State::Backoff;
}

QString HeardByMqtt::status () const
{
  return shared_channel_ ? shared_channel_->status () : status_;
}

HeardByMqtt::Stats const& HeardByMqtt::stats () const
{
  return shared_channel_ ? shared_channel_->stats () : stats_;
}

void HeardByMqtt::check_feed (int window_ms)
{
  if (options_.status_topic.isEmpty ()) return;
  if (shared_channel_)
    {
      if (!shared_channel_->subscribed () || checking_) return;
      checking_ = true;
      check_timer_->start (window_ms);
      if (share_) share_->begin_check (this, shared_channel_.data (), window_ms);
      return;
    }
  if (State::Subscribed != state_ || checking_) return;
  checking_ = true;
  check_first_.clear ();
  check_timer_->start (window_ms);
  write (subscribe_packet (2, options_.status_topic));
}

void HeardByMqtt::extend_check (int window_ms)
{
  if (!checking_ || State::Subscribed != state_) return;
  if (check_timer_->remainingTime () < window_ms)
    {
      check_timer_->start (window_ms);
    }
}

void HeardByMqtt::finish_shared_check (bool emit_result, bool delivering)
{
  if (!checking_) return;
  checking_ = false;
  check_timer_->stop ();
  if (emit_result) Q_EMIT feed_checked (delivering);
}

void HeardByMqtt::cancel_check ()
{
  if (!checking_) return;
  checking_ = false;
  check_timer_->stop ();
  if (shared_channel_)
    {
      if (share_) share_->end_check (this, shared_channel_.data ());
      return;
    }
  if (State::Subscribed == state_) write (unsubscribe_packet (3, options_.status_topic));
}

void HeardByMqtt::start (QString const& topic, QString const& call)
{
  stop ();
  topic_ = topic;
  call_ = call;
  stopping_ = false;
  if (share_)
    {
      auto const key = share_key_for (options_, topic_);
      shared_channel_ = share_->attach (this, key, topic_, call_);
      if (shared_channel_)
        {
          connect (shared_channel_.data (), &HeardByMqtt::spot, this, &HeardByMqtt::spot);
          connect (shared_channel_.data (), &HeardByMqtt::status_changed, this, &HeardByMqtt::set_status);
          set_status (shared_channel_->status ());
          return;
        }
    }
  delay_ms_ = options_.backoff_min_ms;
  start_connection ();
}

void HeardByMqtt::stop ()
{
  stopping_ = true;
  if (shared_channel_)
    {
      finish_shared_check (false);
      auto * ch = shared_channel_.data ();
      ch->disconnect (this);
      shared_channel_.clear ();
      if (share_) share_->detach (this, ch);
      state_ = State::Idle;
      set_status (tr ("stopped"));
      return;
    }
  if (State::Subscribed == state_ && socket_)
    {
      socket_->write (QByteArray {"\xe0\x00", 2});   // DISCONNECT
      socket_->flush ();
    }
  teardown ();
  retry_timer_->stop ();
  state_ = State::Idle;
  set_status (tr ("stopped"));
}

void HeardByMqtt::reconnect (int min_gap_ms)
{
  if (shared_channel_)
    {
      if (share_) share_->reconnect_channel (shared_channel_.data (), min_gap_ms);
      else shared_channel_->reconnect ();
      return;
    }
  if (State::Idle == state_ || topic_.isEmpty ()) return;
  auto const topic = topic_;
  auto const call = call_;
  start (topic, call);
}

void HeardByMqtt::set_status (QString const& s)
{
  if (s != status_)
    {
      status_ = s;
      Q_EMIT status_changed (s);
    }
}

void HeardByMqtt::teardown ()
{
  phase_timer_->stop ();
  watchdog_timer_->stop ();
  check_timer_->stop ();
  checking_ = false;
  buffer_.clear ();                             // never carried to the next connection
  if (socket_)
    {
      socket_->disconnect (this);               // no more signals from it
      socket_->abort ();
      socket_->deleteLater ();
    }
  socket_.clear ();
}

void HeardByMqtt::start_connection ()
{
  teardown ();
  set_status (tr ("connecting to %1").arg (options_.host));
  state_ = State::Connecting;
  ssl_error_.clear ();
  auto const port = options_.port_in_use ();
  QSslSocket * tls_socket {nullptr};
  if (options_.tls)
    {
      if (!QSslSocket::supportsSsl ())
        {
          // no OpenSSL here: say so, never go on in plain
          socket_.clear ();
          state_ = State::Connecting;
          fail (tr ("TLS is not available (no OpenSSL)"));
          return;
        }
      tls_socket = new QSslSocket {this};
      socket_ = tls_socket;
      auto config = QSslConfiguration::defaultConfiguration ();
      if (!options_.extra_cas.isEmpty ()) config.addCaCertificates (options_.extra_cas);
      tls_socket->setSslConfiguration (config);
      tls_socket->setPeerVerifyMode (QSslSocket::VerifyPeer);
      // the first certificate problem is the useful text; the socket's own
      // error after a refused handshake is generic
      connect (tls_socket, QOverload<QList<QSslError> const&>::of (&QSslSocket::sslErrors), this,
               [this] (QList<QSslError> const& errors) {
                 if (ssl_error_.isEmpty () && !errors.isEmpty ()) ssl_error_ = errors.first ().errorString ();
               });
      connect (tls_socket, &QSslSocket::encrypted, this, [this] {
          if (State::Connecting != state_ || !socket_) return;
          set_status (tr ("encrypted (%1)").arg (qobject_cast<QSslSocket *> (socket_.data ())->sessionCipher ().protocolString ()));
          on_connected ();
        });
    }
  else
    {
      socket_ = new QTcpSocket {this};
      connect (socket_.data (), &QTcpSocket::connected, this, &HeardByMqtt::on_connected);
    }
  connect (socket_.data (), &QTcpSocket::readyRead, this, &HeardByMqtt::on_ready_read);
  connect (socket_.data (), &QTcpSocket::disconnected, this, [this] {
      fail (tr ("closed by the broker"));
    });
  connect (socket_.data (), &QAbstractSocket::errorOccurred, this, [this] {
      fail (!ssl_error_.isEmpty () ? ssl_error_ : socket_ ? socket_->errorString () : tr ("socket error"));
    });
  phase_timer_->start (options_.connect_timeout_ms);
  if (tls_socket)
    tls_socket->connectToHostEncrypted (options_.host, port,
                                        options_.tls_name.isEmpty () ? options_.host : options_.tls_name);
  else
    socket_->connectToHost (options_.host, port);
}

bool HeardByMqtt::encrypted () const
{
  if (shared_channel_) return shared_channel_->encrypted ();
  auto const * s = qobject_cast<QSslSocket const *> (socket_.data ());
  return State::Subscribed == state_ && s && s->isEncrypted ();
}

void HeardByMqtt::fail (QString const& reason)
{
  if (stopping_ || State::Idle == state_ || State::Backoff == state_) return;
  bool const was_subscribed = State::Subscribed == state_;
  ++stats_.failures;
  stats_.last_error = reason;
  teardown ();
  auto const rnd = QRandomGenerator::global ()->generateDouble ();
  auto wait = int (delay_ms_ * (0.8 + 0.4 * rnd));
  if (was_subscribed && clock_.elapsed () - subscribed_at_ >= options_.stable_after_ms)
    {
      // It was a good connection.  Everyone else's dropped with it, so
      // do not all come back in the same second.
      delay_ms_ = options_.backoff_min_ms;
      wait = delay_ms_ + int (rnd * qMax (0, options_.first_retry_max_ms - delay_ms_));
    }
  delay_ms_ = qMin (delay_ms_ * 2, options_.backoff_max_ms);
  state_ = State::Backoff;
  set_status (tr ("disconnected (%1) - retry in %2 s").arg (reason).arg (wait / 1000.0, 0, 'f', 1));
  retry_timer_->start (wait);
}

void HeardByMqtt::write (QByteArray const& data)
{
  if (socket_)
    {
      socket_->write (data);
      last_tx_ = clock_.elapsed ();
    }
}

void HeardByMqtt::on_connected ()
{
  if (!socket_ || State::Connecting != state_) return;
  socket_->setSocketOption (QAbstractSocket::KeepAliveOption, 1);
  state_ = State::WaitConnAck;
  phase_timer_->start (options_.handshake_timeout_ms);
  write (connect_packet (client_id (options_.client_prefix, call_), options_.keep_alive_secs));
}

void HeardByMqtt::on_ready_read ()
{
  if (!socket_) return;
  auto const data = socket_->readAll ();
  stats_.bytes_in += data.size ();
  buffer_ += data;
  last_rx_ = clock_.elapsed ();
  process_packets ();
}

void HeardByMqtt::process_packets ()
{
  for (;;)
    {
      Packet p;
      auto const t = take_packet (buffer_, p);
      if (Take::NeedMore == t) return;
      if (Take::Malformed == t)
        {
          fail (tr ("malformed packet"));
          return;
        }
      buffer_.remove (0, p.used);
      if (!dispatch (p)) return;                // the connection has ended
    }
}

bool HeardByMqtt::dispatch (Packet const& p)
{
  switch (state_)
    {
    case State::WaitConnAck:
      if (p.type != CONNACK)
        {
          fail (tr ("expected CONNACK, got packet type %1").arg (p.type));
          return false;
        }
      if (p.body.size () < 2 || p.body[1] != 0)
        {
          fail (tr ("connection refused (code %1)").arg (p.body.size () >= 2 ? int (quint8 (p.body[1])) : -1));
          return false;
        }
      set_status (tr ("connected, subscribing"));
      state_ = State::WaitSubAck;
      phase_timer_->start (options_.handshake_timeout_ms);
      write (subscribe_packet (1, topic_));
      return true;

    case State::WaitSubAck:
      if (p.type != SUBACK)
        {
          fail (tr ("expected SUBACK, got packet type %1").arg (p.type));
          return false;
        }
      if (p.body.size () < 3 || quint8 (p.body[2]) == 0x80)
        {
          fail (tr ("subscription refused"));
          return false;
        }
      phase_timer_->stop ();
      ++stats_.connects;
      subscribed_at_ = last_rx_ = last_tx_ = clock_.elapsed ();
      state_ = State::Subscribed;
      watchdog_timer_->start (qBound (20, options_.ping_every_ms / 2, 1000));
      set_status (tr ("subscribed"));
      return true;

    case State::Subscribed:
      if (PUBLISH == p.type) return handle_publish (p.flags, p.body);
      return true;                              // PINGRESP and the rest

    default:
      return true;
    }
}

bool HeardByMqtt::handle_publish (quint8 flags, QByteArray const& body)
{
  if (body.size () < 2)
    {
      fail (tr ("short PUBLISH"));
      return false;
    }
  int const n = (quint8 (body[0]) << 8) | quint8 (body[1]);
  if (body.size () < 2 + n)
    {
      fail (tr ("PUBLISH topic longer than the packet"));
      return false;
    }
  auto const topic = QString::fromUtf8 (body.mid (2, n));
  int pos = 2 + n;
  if ((flags >> 1) & 3) pos += 2;               // QoS > 0 has a packet id
  if (topic == options_.status_topic)
    {
      // the time of the broker's last spot: a second, different value
      // means spots are flowing
      auto const value = body.mid (pos);
      if (!checking_) return true;
      if (check_first_.isEmpty ()) check_first_ = value;
      else if (value != check_first_)
        {
          cancel_check ();
          Q_EMIT feed_checked (true);
        }
      return state_ == State::Subscribed;
    }
  QJsonParseError err;
  auto const doc = QJsonDocument::fromJson (body.mid (pos), &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject ())
    {
      ++stats_.bad_payloads;
      return true;
    }
  auto s = doc.object ();
  s["topic"] = topic;
  auto const now = QDateTime::currentMSecsSinceEpoch ();
  s["rx"] = double (now);
  ++stats_.spots;
  stats_.last_spot_ms = now;
  Q_EMIT spot (s, bool (flags & 1));
  return state_ == State::Subscribed;           // a slot may have stopped us
}

void HeardByMqtt::watchdog ()
{
  if (State::Subscribed != state_) return;
  auto const now = clock_.elapsed ();
  if (now - last_rx_ > options_.dead_after_ms)
    {
      fail (tr ("nothing received for %1 s").arg (options_.dead_after_ms / 1000.0));
      return;
    }
  // by what we SENT: the broker's keep-alive does not count its own spots
  if (now - last_tx_ >= options_.ping_every_ms)
    {
      write (QByteArray {"\xc0\x00", 2});       // PINGREQ
    }
}
