#ifndef LIVE_CQ_SPOTS_HPP
#define LIVE_CQ_SPOTS_HPP

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include "Network/HeardByReport.hpp"

class QNetworkAccessManager;
class QNetworkReply;

//
// LiveCQSpots - reads the recent spots of one band (or of all, for one call) from the LiveCQ server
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

  // Ask now; an earlier request still waiting is dropped.
  void fetch (Query const&);
  void abort ();
  bool busy () const {return !reply_.isNull ();}

  Q_SIGNAL void spots (QList<HeardByReport> const&);
  Q_SIGNAL void failed (QString const& reason);

private:
  void handle_reply (QNetworkReply *);

  QNetworkAccessManager * manager_;
  QUrl endpoint_ {"https://w3sz.com/getlivecqMessagesLive3.php"};
  QByteArray user_agent_;
  QPointer<QNetworkReply> reply_;
};

#endif
