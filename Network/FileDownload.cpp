
#include "FileDownload.hpp"
#include <QCoreApplication>
#include <QUrl>
#include <QNetworkRequest>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QFileInfo>
#include <QDir>
#include <QIODevice>
#include "qt_helpers.hpp"
#include "Logger.hpp"

namespace
{
  bool is_supported_scheme (QUrl const& url)
  {
    return url.scheme () == QLatin1String {"http"} || url.scheme () == QLatin1String {"https"};
  }
}

FileDownload::FileDownload() : QObject(nullptr)
{
  redirect_count_ = 0;
  url_valid_ = false;
}

FileDownload::~FileDownload()
{
}
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
void FileDownload::errorOccurred(QNetworkReply::NetworkError code)
{
  LOG_INFO(QString{"FileDownload [%1]: errorOccurred %2 -> %3"}.arg(user_agent_).arg(code).arg(reply_->errorString()));
  Q_EMIT error (reply_->errorString ());
  destfile_.cancelWriting ();
  destfile_.commit ();
}
#else
void FileDownload::obsoleteError()
{
  LOG_INFO(QString{"FileDownload [%1]: error -> %3"}.arg(user_agent_).arg(reply_->errorString()));
  Q_EMIT error (reply_->errorString ());
  destfile_.cancelWriting ();
  destfile_.commit ();
}
#endif

void FileDownload::configure(QNetworkAccessManager *network_manager, const QString &source_url, const QString &destination_path, const QString &user_agent)
{
  manager_ = network_manager;
  source_url_ = source_url;
  destination_filename_ = destination_path;
  user_agent_ = user_agent;
}

void FileDownload::store()
{
  if (!destfile_.isOpen())
    {
      LOG_INFO(QString{ "FileDownload [%1]: file is not open."}.arg(user_agent_));
      return;
    }

  qint64 const available = reply_->bytesAvailable ();
  if (available <= 0)
    {
      return;
    }

  if (bytes_received_ + available > max_download_bytes)
    {
      LOG_INFO(QString{ "FileDownload [%1]: download exceeded %2 bytes"}.arg(user_agent_).arg(max_download_bytes));
      abort_failed_download (tr ("Network Error - download exceeds the %1 MiB limit")
                             .arg (max_download_bytes / (1024 * 1024)));
      return;
    }

  QByteArray const chunk = reply_->read (available);
  if (destfile_.write (chunk) != chunk.size ())
    {
      LOG_INFO(QString{ "FileDownload [%1]: write failed: %2"}.arg(user_agent_).arg(destfile_.errorString()));
      abort_failed_download (tr ("File System Error - cannot write:\n\'%1\'")
                             .arg (destfile_.fileName ()));
      return;
    }
  bytes_received_ += chunk.size ();
}

void FileDownload::replyComplete()
{

  LOG_DEBUG(QString{ "FileDownload [%1]: replyComplete"}.arg(user_agent_));
  if (!reply_)
  {
    Q_EMIT load_finished ();
    return;           // we probably deleted it in an earlier call
  }

  QUrl redirect_url {reply_->attribute (QNetworkRequest::RedirectionTargetAttribute).toUrl ()};

  if (reply_->error () == QNetworkReply::NoError && !redirect_url.isEmpty ())
  {
    QUrl const resolved_redirect {reply_->url ().resolved (redirect_url)};
    if (!is_supported_scheme (resolved_redirect)
        || (request_.url ().scheme () == QLatin1String {"https"}
            && resolved_redirect.scheme () == QLatin1String {"http"}))
    {
      fail_download (tr ("Network Error - refusing redirect to:\n\'%1\'")
                     .arg (resolved_redirect.toDisplayString ()));
    }
    else if ("https" == resolved_redirect.scheme () && !QSslSocket::supportsSsl ())
    {
      fail_download (tr ("Network Error - SSL/TLS support not installed, cannot fetch:\n\'%1\'")
                     .arg (resolved_redirect.toDisplayString ()));
    }
    else if (++redirect_count_ < 10) // maintain sanity
    {
      // follow redirect
      download (resolved_redirect);
    }
    else
    {
      fail_download (tr ("Network Error - Too many redirects:\n\'%1\'")
                     .arg (resolved_redirect.toDisplayString ()));
    }
  }
  else if (reply_->error () != QNetworkReply::NoError)
  {
    destfile_.cancelWriting();
    destfile_.commit();
    url_valid_ = false;     // reset
    // report errors that are not due to abort
    if (QNetworkReply::OperationCanceledError != reply_->error ())
    {
      Q_EMIT download_error (tr ("Network Error:\n%1")
                                              .arg (reply_->errorString ()));
    }
    Q_EMIT load_finished ();
  }
  else
  {
      if (!url_valid_)
      {
        // now get the body content
        url_valid_ = true;
        download (reply_->url ().resolved (redirect_url));
      }
      else // the body has completed. Save it.
      {
        url_valid_ = false; // reset
        if (destfile_.commit ())
          Q_EMIT complete (destination_filename_);
        else
          fail_download (tr ("Could not save %1: %2").arg (destination_filename_, destfile_.errorString ()));
      }
  }

  if (reply_ && reply_->isFinished ())
  {
    reply_->deleteLater ();
  }

}

void FileDownload::downloadComplete(QNetworkReply *data)
{
  if (data != reply_)
    {
      return;
    }

  // make a temp file in the same place as the file we're downloading. Needs to be on the same
  // filesystem as where we eventually want to 'mv' it.

  QUrl r = request_.url();
  LOG_INFO(QString{"FileDownload [%1]: finished %2 of %3 -> %4 (%5)"}.arg(user_agent_).arg(data->operation()).arg(source_url_).arg(destination_filename_).arg(r.url()));

#ifdef DEBUG_FILEDOWNLOAD
  LOG_INFO("Request Headers:");
  Q_FOREACH (const QByteArray& hdr, request_.rawHeaderList()) {
      LOG_INFO(QString{ "%1 -> %2"}.arg(QString(hdr)).arg(QString(request_.rawHeader(hdr))));
  }

  LOG_INFO("Response Headers:");
  Q_FOREACH (const QByteArray& hdr, reply_->rawHeaderList()) {
      LOG_INFO(QString{ "%1 -> %2"}.arg(QString(hdr)).arg(QString(reply_->rawHeader(hdr))));
  }
#endif
  data->deleteLater();
}

void FileDownload::start_download()
{
  url_valid_ = false;
  redirect_count_ = 0;
  bytes_received_ = 0;
  download(QUrl(source_url_));
}

void FileDownload::download(QUrl qurl)
{
  if (!is_supported_scheme (qurl))
    {
      LOG_INFO(QString{"FileDownload [%1]: unsupported URL scheme for %2"}.arg(user_agent_).arg(qurl.toDisplayString()));
      fail_download (tr ("Network Error - unsupported URL scheme: %1").arg (qurl.toDisplayString ()));
      return;
    }

  request_.setUrl(qurl);

#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
  if (QNetworkAccessManager::Accessible != manager_->networkAccessible ())
      {
        // try and recover network access for QNAM
        manager_->setNetworkAccessible (QNetworkAccessManager::Accessible);
      }
#endif

  LOG_INFO(QString{"FileDownload [%1]: Starting download of %2 to %3"}.arg(user_agent_).arg(source_url_).arg(destination_filename_));

  request_.setAttribute(QNetworkRequest::RedirectPolicyAttribute
                        , QNetworkRequest::NoLessSafeRedirectPolicy);
  request_.setRawHeader("Accept", "*/*");
  request_.setRawHeader ("User-Agent", user_agent_.toLocal8Bit());  // Must have a UA for some sites, like country-files

  if (!url_valid_)
  {
    reply_ = manager_->head(request_);
  }
  else
  {
    QFileInfo const destination {destination_filename_};
    QDir {}.mkpath (destination.absolutePath ());
    destfile_.setFileName (destination.absoluteFilePath ());
    if (!destfile_.open (QIODevice::WriteOnly))
    {
      fail_download (tr ("Could not open %1: %2").arg (destination_filename_, destfile_.errorString ()));
      return;
    }
    reply_ = manager_->get (request_);
  }

  QObject::connect(manager_, &QNetworkAccessManager::finished, this, &FileDownload::downloadComplete, Qt::UniqueConnection);
  QObject::connect(reply_, &QNetworkReply::downloadProgress, this, &FileDownload::downloadProgress, Qt::UniqueConnection);
  QObject::connect(reply_, &QNetworkReply::finished, this, &FileDownload::replyComplete, Qt::UniqueConnection);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
  QObject::connect(reply_, &QNetworkReply::errorOccurred,this, &FileDownload::errorOccurred, Qt::UniqueConnection);
#else
  QObject::connect(reply_, QOverload<QNetworkReply::NetworkError>::of(&QNetworkReply::error), this, &FileDownload::obsoleteError, Qt::UniqueConnection);
#endif
  QObject::connect(reply_, &QNetworkReply::readyRead, this, &FileDownload::store, Qt::UniqueConnection);
}

void FileDownload::abort_failed_download (QString const& reason)
{
  auto * failed_reply = reply_.data ();
  reply_.clear ();
  // abort() can emit finished() synchronously.
  disconnect (failed_reply, nullptr, this, nullptr);
  failed_reply->abort ();
  failed_reply->deleteLater ();
  fail_download (reason);
}

void FileDownload::fail_download (QString const& reason)
{
  if (destfile_.isOpen ())
  {
    destfile_.cancelWriting ();
    destfile_.commit ();
  }
  url_valid_ = false;
  Q_EMIT error (reason);
  Q_EMIT download_error (reason);
  Q_EMIT load_finished ();
}

void FileDownload::downloadProgress(qint64 received, qint64 total)
{
  LOG_DEBUG(QString{"FileDownload: [%1] Progress %2 from %3, total %4, so far %5"}.arg(user_agent_).arg(destination_filename_).arg(source_url_).arg(total).arg(received));
  Q_EMIT progress(QString{"%4 bytes downloaded"}.arg(received));
}

void FileDownload::abort ()
{
  if (reply_ && reply_->isRunning ())
  {
    reply_->abort ();
  }
}
