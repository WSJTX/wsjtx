#include "LiveCQSpots.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>

namespace
{
  // The server's bands (getlivecqMessagesLive3.php), in MHz
  struct BandBit {unsigned bit; double low, high;};
  BandBit constexpr bands[] = {
    {1, 50, 54}, {2, 144, 148}, {4, 219, 225}, {8, 420, 450}, {16, 902, 928}, {32, 1240, 1300},
    {64, 2300, 2450}, {128, 3300, 3500}, {256, 5650, 5850}, {512, 10000, 10500}, {1024, 24000, 1e9},
  };

  bool loopback (QUrl const& url)
  {
    auto const host = url.host ();
    return host == "127.0.0.1" || host == "localhost" || host == "::1";
  }
}

LiveCQSpots::LiveCQSpots (QObject * parent)
  : QObject {parent}
  , manager_ {new QNetworkAccessManager {this}}
{
}

LiveCQSpots::~LiveCQSpots ()
{
  abort ();
}

bool LiveCQSpots::set_endpoint (QUrl const& endpoint)
{
  if (!endpoint.isValid () || endpoint.host ().isEmpty ()
      || (endpoint.scheme ().compare ("https", Qt::CaseInsensitive) != 0
          && !(endpoint.scheme ().compare ("http", Qt::CaseInsensitive) == 0 && loopback (endpoint))))
    {
      Q_EMIT failed (tr ("LiveCQ endpoint must be a valid https URL: %1").arg (endpoint.toString ()));
      return false;
    }
  endpoint_ = endpoint;
  return true;
}

unsigned LiveCQSpots::band_sum_for (quint64 frequency_hz)
{
  auto const mhz = frequency_hz / 1e6;
  for (auto const& b : bands)
    if (mhz >= b.low && mhz < b.high) return b.bit;
  return 0;
}

QUrl LiveCQSpots::url_for (QUrl const& endpoint, Query const& q)
{
  QUrlQuery query;
  query.addQueryItem ("bandSum", QString::number (q.band_sum));
  query.addQueryItem ("lastHour", "true");
  query.addQueryItem ("limit1", QString::number (q.limit));
  if (!q.callsign.trimmed ().isEmpty ())
    {
      query.addQueryItem ("useCallsign", "true");
      query.addQueryItem ("callsignName", q.callsign.trimmed ().toUpper ());
    }
  QUrl url {endpoint};
  url.setQuery (query);
  return url;
}

bool LiveCQSpots::parse (QByteArray const& reply, QList<HeardByReport>& out)
{
  out.clear ();
  QJsonParseError err;
  auto const doc = QJsonDocument::fromJson (reply, &err);
  if (err.error != QJsonParseError::NoError || !doc.isArray ()) return false;
  for (auto const& value : doc.array ())
    {
      auto const o = value.toObject ();
      HeardByReport r;
      r.source = HeardByReport::Source::LiveCq;
      // a hashed call is posted as "<K1ABC>"; PSK Reporter has the plain call
      r.sender = o["callsign"].toString ().remove ('<').remove ('>').trimmed ().toUpper ();
      r.sender_grid = o["grid"].toString ().trimmed ();
      r.receiver = o["spotter"].toString ().remove ('<').remove ('>').trimmed ().toUpper ();
      r.locator = o["spottergrid"].toString ().trimmed ();
      r.mode = o["mode"].toString ().trimmed ();
      r.snr = qRound (o["dB"].toVariant ().toDouble ());
      r.sked = o["skedfreq"].toVariant ().toString ().trimmed ();
      r.rx_offset = o["rxfreq"].toVariant ().toString ().trimmed ();
      r.dt = o["dt"].toVariant ().toString ().trimmed ();
      // "0000-00-00 00:00:00" (a date the server could not read) is not a time
      auto const text = o["utcdatetime"].toString ().trimmed ();
      auto const date = QDate::fromString (text.left (10), "yyyy-MM-dd");
      auto const time = QTime::fromString (text.mid (11), "HH:mm:ss");
      if (r.sender.isEmpty () || r.receiver.isEmpty () || !date.isValid () || !time.isValid ()) continue;
      r.when = QDateTime {date, time, Qt::UTC}.toSecsSinceEpoch ();     // (not via local time: no DST gap)
      // sked frequency (MHz) plus the audio offset
      auto const& sked = r.sked;
      bool ok = false;
      auto mhz = sked.toDouble (&ok);
      // QMAP writes the MHz and a negative kHz offset side by side, the offset padded with a
      // zero to three characters: "1296.-40" is 1296 MHz - 40 kHz, "1296.0-5" 1296 MHz - 5 kHz
      static QRegularExpression const mhz_and_khz {R"(^(\d+)\.0*(-\d+)$)"};
      auto const split = mhz_and_khz.match (sked);
      if (split.hasMatch ())
        {
          mhz = split.captured (1).toDouble () + split.captured (2).toDouble () / 1000.0;
          ok = true;
        }
      if (!ok || mhz <= 0) mhz = o["band"].toVariant ().toDouble ();
      if (mhz < 1) continue;                     // the server's placeholder rows (0.01)
      r.frequency = static_cast<quint64> (qMax (0.0, mhz * 1e6 + o["rxfreq"].toVariant ().toDouble ()));
      // the same spot has the same id in every reply: receiver, time, sender, mode and band;
      // the audio offset may differ
      r.id = HeardByReport::id_of (r.receiver, r.when, 0, r.sender + "|" + r.mode + "|" + o["band"].toVariant ().toString ());
      out << r;
    }
  return true;
}

void LiveCQSpots::fetch (Query const& q)
{
  abort ();
  query_ = q;
  if (share_)
    {
      key_ = url_for (endpoint_, q).toString ();
      auto const r = share_->replies_.constFind (key_);
      if (r != share_->replies_.constEnd () && r->age.elapsed () < share_->fresh_ms_)
        {
          // the server was asked this a moment ago; the reply comes after this call returns, as a new one would
          auto const id = delivery_ = ++delivery_serial_;
          auto const list = r->spots;
          QMetaObject::invokeMethod (this, [this, id, list] {
              if (delivery_ != id) return;
              delivery_ = 0;
              Q_EMIT spots (list);
            }, Qt::QueuedConnection);
          return;
        }
      auto const lead = share_->asking_.value (key_);
      if (lead && lead != this)
        {
          lead->followers_ << this;
          leader_ = lead;
          return;
        }
      share_->asking_[key_] = this;
    }
  send (q);
}

void LiveCQSpots::send (Query const& q)
{
  QNetworkRequest request {url_for (endpoint_, q)};
  request.setAttribute (QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  if (!user_agent_.isEmpty ()) request.setRawHeader ("User-Agent", user_agent_);
  // livecq.html asks the same way: the server (and anything between) may keep a reply for the
  // same address, and the newest spots are the point
  request.setRawHeader ("Cache-Control", "no-store");
  request.setAttribute (QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
  request.setTransferTimeout (30 * 1000);          // a stalled request must not block the next
#endif
  auto * reply = manager_->get (request);
  reply_ = reply;
  connect (reply, &QNetworkReply::finished, this, [this, reply] {handle_reply (reply); });
}

void LiveCQSpots::abort ()
{
  delivery_ = 0;
  if (leader_)
    {
      leader_->followers_.removeAll (this);
      leader_.clear ();
    }
  if (!reply_) return;
  auto * reply = reply_.data ();
  reply_.clear ();
  disconnect (reply, nullptr, this, nullptr);
  reply->abort ();
  reply->deleteLater ();
  // whoever waited for this reply is still owed one: the first of them asks for all
  if (share_ && share_->asking_.value (key_) == this) share_->asking_.remove (key_);
  QPointer<LiveCQSpots> next;
  while (!next && !followers_.isEmpty ()) next = followers_.takeFirst ();
  if (next)
    {
      auto const rest = followers_;
      followers_.clear ();
      next->leader_.clear ();
      for (auto const& f : rest)
        if (f)
          {
            f->leader_ = next;
            next->followers_ << f;
          }
      if (share_) share_->asking_[key_] = next;
      next->send (next->query_);
    }
  followers_.clear ();
}

void LiveCQSpots::handle_reply (QNetworkReply * reply)
{
  reply->deleteLater ();
  if (reply != reply_) return;
  reply_.clear ();
  auto const status = reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).toInt ();
  if (status && (status < 200 || status >= 300))
    {
      answer ({}, tr ("LiveCQ: HTTP %1").arg (status));
      return;
    }
  if (reply->error () != QNetworkReply::NoError)
    {
      answer ({}, tr ("LiveCQ: %1").arg (reply->errorString ()));
      return;
    }
  QList<HeardByReport> list;
  if (!parse (reply->readAll (), list))
    {
      answer ({}, tr ("LiveCQ: unexpected reply"));
      return;
    }
  answer (list, {});
}

// Our own question first, then the ones that waited for this reply.
void LiveCQSpots::answer (QList<HeardByReport> const& list, QString const& failure)
{
  auto const followers = followers_;
  followers_.clear ();
  if (share_)
    {
      if (share_->asking_.value (key_) == this) share_->asking_.remove (key_);
      if (failure.isEmpty ())
        {
          for (auto it = share_->replies_.begin (); it != share_->replies_.end ();)
            {
              if (it->age.elapsed () >= share_->fresh_ms_) it = share_->replies_.erase (it);
              else ++it;
            }
          auto & r = share_->replies_[key_];
          r.age.start ();
          r.spots = list;
        }
    }
  for (auto const& f : followers)
    if (f) f->leader_.clear ();
  auto const deliver = [&] (LiveCQSpots * to) {
      if (failure.isEmpty ()) Q_EMIT to->spots (list); else Q_EMIT to->failed (failure);
    };
  deliver (this);
  for (auto const& f : followers)
    if (f) deliver (f.data ());
}
