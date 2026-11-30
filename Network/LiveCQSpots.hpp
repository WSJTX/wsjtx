#ifndef LIVE_CQ_SPOTS_HPP
#define LIVE_CQ_SPOTS_HPP

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include "Network/HeardByReport.hpp"

class LiveCQSpots;
class QNetworkAccessManager;
class QNetworkReply;

//
// LiveCQSpotsShare - LiveCQSpots objects that are given the same share ask the server once when
// they ask the same question: a request in flight answers a second asker too, and so does a reply
// younger than fresh_ms.  A different question (another band, call or limit) is asked separately.
// While a question is shared, busy () is also true for an object that waits for another's request
// or for a stored reply, and abort () of the object that sent the request hands it to the next.
//
class LiveCQSpotsShare final
  : public QObject
{
public:
  static int constexpr default_fresh_ms = 10 * 1000;

  explicit LiveCQSpotsShare (QObject * parent = nullptr) : QObject {parent} {}
  void set_fresh_ms (int ms) {fresh_ms_ = ms;}

private:
  friend class LiveCQSpots;
  struct Reply
  {
    QElapsedTimer age;
    QList<HeardByReport> spots;
  };
  int fresh_ms_ {default_fresh_ms};
  QHash<QString, Reply> replies_;                   // by request address
  QHash<QString, QPointer<LiveCQSpots>> asking_;    // who has that request in flight
};

//
// LiveCQSpots - reads the recent spots of one band, or of every band, from the LiveCQ server
// (getlivecqMessagesLive3.php, the script livecq.html uses; it needs no key).
// Each reply is up to `limit` of the last hour's spots, newest first, so the
// caller asks again now and then; the model drops the spots it already has.
//
class LiveCQSpots final
  : public QObject
{
  Q_OBJECT

public:
  struct Query
  {
    unsigned band_sum {0};      // the server's band bits, see band_sum_for
    QString callsign;           // only spots of this call; empty = all
    int limit {200};            // the server allows 500
  };

  explicit LiveCQSpots (QObject * parent = nullptr);
  ~LiveCQSpots () override;

  // https only; plain http is accepted for the loopback address (tests).
  bool set_endpoint (QUrl const&);
  QUrl endpoint () const {return endpoint_;}
  void set_user_agent (QByteArray const& agent) {user_agent_ = agent;}

  // The server's band bit for a frequency in Hz (50 MHz and up), 0 if none.
  static unsigned band_sum_for (quint64 frequency_hz);
  static QUrl url_for (QUrl const& endpoint, Query const&);
  // The spots in a reply; false (and no spots) if it is not the expected JSON.
  static bool parse (QByteArray const& reply, QList<HeardByReport>& spots);
  // A sked frequency the feed could have sent: a finite number of MHz from 1 up to (not including) 1e6.
  static bool usable_sked_mhz (double mhz);

  // Ask now; an earlier request still waiting is dropped.  With a share, a question that is
  // already in flight or was answered a moment ago is not sent again.
  void fetch (Query const&);
  void abort ();
  bool busy () const {return !reply_.isNull () || !leader_.isNull () || delivery_;}
  void set_share (LiveCQSpotsShare * share) {share_ = share;}

  Q_SIGNAL void spots (QList<HeardByReport> const&);
  Q_SIGNAL void failed (QString const& reason);

private:
  void send (Query const&);
  void handle_reply (QNetworkReply *);
  void answer (QList<HeardByReport> const&, QString const& failure);

  QNetworkAccessManager * manager_;
  QUrl endpoint_ {"https://w3sz.com/getlivecqMessagesLive3.php"};
  QByteArray user_agent_;
  QPointer<QNetworkReply> reply_;
  QPointer<LiveCQSpotsShare> share_;
  QString key_;                          // the request's address, while it is shared
  Query query_;
  QPointer<LiveCQSpots> leader_;         // whose request answers ours
  QList<QPointer<LiveCQSpots>> followers_;   // whose questions our request answers
  unsigned delivery_ {0};                // a stored reply on its way to the caller (its number)
  unsigned delivery_serial_ {0};
};

#endif
