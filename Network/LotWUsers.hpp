#ifndef LOTW_USERS_HPP_
#define LOTW_USERS_HPP_

#include <boost/core/noncopyable.hpp>
#include <QObject>
#include <QDateTime>
#include <QHash>
#include <QString>
#include "pimpl_h.hpp"

class QString;
class QDate;
class QNetworkAccessManager;

//
// LotWUsers - Lookup Logbook of the World users
//
class LotWUsers final
  : public QObject
{
  Q_OBJECT

public:
  struct Activity final
  {
    bool available {false};
    bool listed {false};
    // An invalid date means the directory did not supply a valid upload date.
    QDate last_upload_utc;
    quint64 revision {0};
    QString source_id;
    // Local file modification time, not an assertion of feed publication time.
    QDateTime directory_modified_utc;
    QDateTime loaded_utc;
    bool refreshing {false};
    QString error;
  };

  // A captured directory remains coherent when a later refresh publishes.
  class Snapshot final
  {
  public:
    Activity lookup (QString const& call) const;
  private:
    friend class LotWUsers;
    QHash<QString, QDate> users_;
    Activity status_;
  };

  explicit LotWUsers (QNetworkAccessManager *, QObject * parent = 0);
  ~LotWUsers ();

  void set_local_file_path (QString const&);

  Q_SLOT void load (QString const& url, bool fetch = true, bool force_download = false);
  Q_SLOT void set_age_constraint (qint64 uploaded_since_days);

  // returns true if the specified call sign 'call' has uploaded their
  // log to LotW in the last 'age_constraint_days' days
  bool user (QString const& call) const;

  Snapshot snapshot () const;

  Q_SIGNAL void LotW_users_error (QString const& reason) const;
  Q_SIGNAL void progress (QString const& reason) const;
  Q_SIGNAL void load_finished () const;

private:
  class impl;
  pimpl<impl> m_;
};

#endif
