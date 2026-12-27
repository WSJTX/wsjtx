#ifndef WSJTX_LOGBOOK_ADIFLOG_HPP
#define WSJTX_LOGBOOK_ADIFLOG_HPP

#include <QByteArray>
#include <QDir>
#include <QStringList>

class AdifLog final
{
public:
  AdifLog (QString const& path, QDir const& data);

  struct Append
  {
    enum State {Failed, Written, Pending} state {Failed};
    qint64 offset {0};
    QByteArray bytes;
  };

  Append append (QByteArray const& record) const;
  bool erase () const;
  QStringList pending () const;
  QStringList for_review () const;
  // Return true if the local records or shared log changed during the retry.
  bool retry () const;

private:
  QStringList files (QString const& filter) const;

  QString path_;
  QDir recovery_;
};

#endif
