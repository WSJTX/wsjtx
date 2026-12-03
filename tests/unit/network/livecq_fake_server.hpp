#ifndef LIVECQ_FAKE_SERVER_HPP__
#define LIVECQ_FAKE_SERVER_HPP__

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <utility>

// A web server on the loopback address that answers every request with one
// canned reply (or, when the request names a call, the reply set for a call) and
// remembers the requests.
class LiveCQFakeServer : public QObject
{
public:
  explicit LiveCQFakeServer (QByteArray body, int status = 200)
    : body_ {std::move (body)}, status_ {status}
  {
    server_.listen (QHostAddress::LocalHost);
    connect (&server_, &QTcpServer::newConnection, this, [this] {
        auto * s = server_.nextPendingConnection ();
        auto * buffer = new QByteArray;                  // a request may arrive in pieces
        connect (s, &QObject::destroyed, s, [buffer] {delete buffer; });
        connect (s, &QTcpSocket::readyRead, s, [this, s, buffer] {
            buffer->append (s->readAll ());
            if (!buffer->contains ("\r\n\r\n")) return;
            requests_ << QString::fromLatin1 (*buffer);
            buffer->clear ();
            auto const& body = !call_body_.isNull () && requests_.last ().contains ("callsignName=") ? call_body_ : body_;
            s->write ("HTTP/1.1 " + QByteArray::number (status_) + " X\r\nContent-Type: application/json\r\n"
                      "Content-Length: " + QByteArray::number (body.size ()) + "\r\nConnection: close\r\n\r\n" + body);
            s->disconnectFromHost ();
          });
      });
  }
  // the reply to a request that asks for one call (the real server filters by call)
  void set_call_body (QByteArray body) {call_body_ = std::move (body);}
  QUrl url () const {return QUrl {QString {"http://127.0.0.1:%1/getlivecqMessagesLive3.php"}.arg (server_.serverPort ())};}
  QStringList requests () const {return requests_;}
  QString request () const {return requests_.value (requests_.size () - 1);}

private:
  QTcpServer server_;
  QByteArray body_;
  QByteArray call_body_;
  int status_;
  QStringList requests_;
};

#endif
