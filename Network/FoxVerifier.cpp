#include "FoxVerifier.hpp"
#include "Logger.hpp"

#include <QRegularExpression>
#include <QStringList>
#include <QTimer>

namespace
{
  bool is_six_digit_code (QString const& token)
  {
    if (token.size () != 6) return false;
    for (auto const ch : token)
      {
        if (ch < QLatin1Char {'0'} || ch > QLatin1Char {'9'}) return false;
      }
    return true;
  }

  bool is_valid_code_token (QString const& token, QString const& expected_code)
  {
    auto const expected = expected_code.trimmed ();
    if (!expected.isEmpty ()) return token == expected;
    return is_six_digit_code (token);
  }
}

FoxVerifier::FoxVerifier(QString user_agent, QNetworkAccessManager *manager,QString base_url, QString callsign, QDateTime timestamp, QString code, unsigned int hz=750) : QObject(nullptr)
{
  manager_ = manager;
  finished_ = false;
  errored_ = false;
  callsign_ = callsign;
  code_ = code;
  ts_ = timestamp;
  hz_ = hz;

  // make sure we URLencode the callsign, for things like E51D/MM
  QString encodedCall = QString::fromUtf8(QUrl::toPercentEncoding(callsign));
  QString const normalized_base = normalize_url(base_url);
  QString base = normalized_base.isEmpty() ? default_url() : normalized_base;
  while (base.endsWith('/')) base.chop(1);
  QString url = QString("%1/check/").arg(base) + encodedCall + QString("/%1/%2.text").arg(timestamp.toString(Qt::ISODate)).arg(code);
  LOG_INFO(QString("FoxVerifier: url %1").arg(url).toStdString());
  q_url_ = QUrl(url);
  if (manager_ == nullptr) {
    LOG_INFO("FoxVerifier: manager is null, creating new one");
    manager_ = new QNetworkAccessManager(this);
  }
  if (q_url_.isValid()) {
    request_ = QNetworkRequest(q_url_);
    request_.setRawHeader( "User-Agent" , user_agent.toUtf8());
    request_.setRawHeader( "Accept" , "*/*" );
    request_.setAttribute(QNetworkRequest::RedirectPolicyAttribute
                          , QNetworkRequest::NoLessSafeRedirectPolicy);

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    request_.setTransferTimeout(FOXVERIFIER_DEFAULT_TIMEOUT_MSEC);
#endif

    reply_ =  manager_->get(request_);
    connect(reply_, &QNetworkReply::finished, this, &FoxVerifier::httpFinished);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(reply_, &QNetworkReply::errorOccurred, this, &FoxVerifier::errorOccurred);
#endif
    connect(reply_, &QNetworkReply::redirected, this, &FoxVerifier::httpRedirected);
    connect(reply_, &QNetworkReply::encrypted, this, &FoxVerifier::httpEncrypted);
#if QT_CONFIG(ssl)
    connect(reply_, &QNetworkReply::sslErrors, this, &FoxVerifier::sslErrors);
#else
    LOG_INFO("FoxVerifier: ssl not supported");
#endif

  } else {
    finished_ = true;
    LOG_INFO(QString("FoxVerifier: url invalid ! %1").arg(url).toStdString());
    QTimer::singleShot(0, this, [this] {
      emit verifyError(0, ts_, callsign_, code_, hz_, tr("Invalid verifier URL"));
    });
  }
}

FoxVerifier::~FoxVerifier() {
}

bool FoxVerifier::finished() {
  return finished_;
}

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
void FoxVerifier::errorOccurred(QNetworkReply::NetworkError code)
{
  if (!reply_) return;
  int status =  reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  QString reason = reply_->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
  errored_ = true;
  error_reason_ = reply_->errorString();
  if (reply_->error() != QNetworkReply::NoError) {

    LOG_INFO(QString("FoxVerifier: errorOccurred status %1 error [%2][%3] isFinished %4 isrunning %5 code %6").arg(status).arg(
            reason).arg(error_reason_).arg(reply_->isFinished()).arg(reply_->isRunning()).arg(code).toStdString());
    return;
  }
  // TODO emit
}
#endif

void FoxVerifier::httpFinished()
{
  if (!reply_) return;
  auto * const reply = reply_;
  reply_ = nullptr;
  int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  QString reason = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
  constexpr int max_response_bytes = 1024;
  QString error_string;
  QByteArray body;
  if (reply->error() != QNetworkReply::NoError) {
    error_string = reply->errorString();
    if (error_string.isEmpty()) error_string = tr("Network request failed");
  } else if (status < 200 || status >= 300) {
    error_string = tr("Verifier returned HTTP %1").arg(status);
  } else {
    body = reply->read(max_response_bytes + 1);
    if (body.size() > max_response_bytes)
      error_string = tr("Verifier response exceeds %1 bytes").arg(max_response_bytes);
  }
  finished_ = true;
  reply->deleteLater();
  if (!error_string.isEmpty()) {
    LOG_INFO(QString("FoxVerifier: httpFinished error:[%1 - %2] msg:[%3]").arg(status).arg(reason).arg(error_string).toStdString());
    errored_ = true;
    error_reason_ = error_string;
    emit verifyError(status, ts_, callsign_, code_, hz_, error_string);
    return;
  }
  return_value = QString::fromUtf8(body);
  LOG_INFO(QString("FoxVerifier: httpFinished status:[%1 - %2] body:[%3] ").arg(status).arg(reason).arg(return_value).toStdString());
  emit verifyComplete(status, ts_, callsign_, code_, hz_, return_value);
}

#ifndef QT_NO_SSL
void FoxVerifier::sslErrors(const QList<QSslError> &errors)
{
  QStringList messages;
  messages.reserve(errors.size());
  for (auto const& error : errors) {
    messages.append(error.errorString());
  }
  LOG_INFO(QString("FoxVerifier: sslErrors [%1]").arg(messages.join("; ")).toStdString());
}
#endif

void FoxVerifier::httpRedirected(const QUrl &url) {
  LOG_INFO(QString("FoxVerifier: redirected to %1").arg(url.toString()).toStdString());
}

void FoxVerifier::httpEncrypted() {
  LOG_INFO("FoxVerifier: httpEncrypted");
}

QString FoxVerifier::formatDecodeMessage(QDateTime ts, QString callsign, unsigned int hz_, QString const& verify_message, QString const& expected_code) {
  // Accept "<timestamp> <callsign> <code> <VERIFIED|INVALID>" (9dx.cc) as well
  // as shorter "<callsign> [code] <VERIFIED|INVALID>" and
  // "<timestamp> <callsign> <VERIFIED|INVALID>" replies from custom verifiers.
  auto const trimmed_call = callsign.trimmed ();
  auto const trimmed_msg = verify_message.trimmed ();
  if (trimmed_call.isEmpty () || trimmed_msg.isEmpty ()
      || trimmed_msg.contains (QLatin1Char {'\r'})
      || trimmed_msg.contains (QLatin1Char {'\n'})) {
    return QString{};
  }
  auto const tokens = trimmed_msg.split (QRegularExpression {"\\s+"},
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
                                         Qt::SkipEmptyParts
#else
                                         QString::SkipEmptyParts
#endif
  );
  if (tokens.size () < 2 || tokens.size () > 4) {
    return QString{};
  }
  auto const& verdict = tokens.last ();
  QString label;
  if (verdict == QLatin1String {"VERIFIED"}) {
    label = QStringLiteral ("verified");
  } else if (verdict == QLatin1String {"INVALID"}) {
    label = QStringLiteral ("invalid");
  } else {
    return QString{};
  }

  auto const matches_call = [&trimmed_call] (QString const& token) {
    return token.compare (trimmed_call, Qt::CaseInsensitive) == 0;
  };
  auto const is_iso_timestamp = [] (QString const& token) {
    return QDateTime::fromString (token, Qt::ISODate).isValid ();
  };
  bool bound = false;
  if (tokens.size () == 4) {
    bound = is_iso_timestamp (tokens.at (0))
      && matches_call (tokens.at (1))
      && is_valid_code_token (tokens.at (2), expected_code);
  } else if (tokens.size () == 3) {
    bound = (matches_call (tokens.at (0)) && is_valid_code_token (tokens.at (1), expected_code))
      || (is_iso_timestamp (tokens.at (0)) && matches_call (tokens.at (1)));
  } else {
    bound = matches_call (tokens.at (0));
  }
  if (!bound) {
    return QString{};
  }

  QTime rx_time = ts.time();
  QString hz=QString("%1").arg(hz_, 4, 10 ); // insert Hz
  return QString("%1   0  0.0 %2 ~  %3 %4").arg(rx_time.toString("hhmmss")).arg(hz).arg(trimmed_call).arg(label);
}

QString FoxVerifier::default_url() {
  return QString(FOXVERIFIER_DEFAULT_BASE_URL);
}

QString FoxVerifier::normalize_url(QString const& text) {
  auto const trimmed = text.trimmed();
  if (trimmed.isEmpty()) {
    return default_url();
  }
  // On Windows, fromUserInput can mistake an address like [::1]:8080 for a drive path.
  QUrl url = trimmed.startsWith(QLatin1Char {'['})
    ? QUrl {QLatin1String {"http://"} + trimmed}
    : QUrl::fromUserInput(trimmed);
  if (!url.isValid() || url.host().isEmpty()
      || (url.scheme() != QLatin1String {"http"} && url.scheme() != QLatin1String {"https"})) {
    return {};
  }
  // The verifier appends its own path, so a query or fragment cannot be kept.
  url.setQuery(QString {});
  url.setFragment(QString {});
  return url.toString();
}
