// -*- Mode: C++ -*-
#ifndef LogQSO_H_
#define LogQSO_H_

#include <QDialog>

#include <QString>
#include <QScopedPointer>
#include <QDateTime>

#include "DataDirectories.hpp"
#include "HelpTextWindow.hpp"
#include "LoggingPreferences.hpp"
#include "QsoLogData.hpp"
#include "Radio.hpp"

namespace Ui {
  class LogQSO;
}

class Bands;
class QSettings;
class QByteArray;
class LogBook;

class LogQSO : public QDialog
{
  Q_OBJECT

public:
  explicit LogQSO(QString const& programTitle, QSettings *, DataDirectories const&,
                  Bands const *, LoggingPreferences const *, LogBook *, QWidget *parent = 0);
  ~LogQSO();
  void initLogQSO(QsoLogData const&);
  void storeSettings () const;

public slots:
  void accept();

signals:
  void acceptQSO (QDateTime const& QSO_date_off, QString const& call, QString const& grid
                  , Radio::Frequency dial_freq, QString const& mode
                  , QString const& rpt_sent, QString const& rpt_received
                  , QString const& tx_power, QString const& comments
                  , QString const& name, QDateTime const& QSO_date_on,  QString const& operator_call
                  , QString const& my_call, QString const& my_grid
                  , QString const& exchange_sent, QString const& exchange_rcvd
                  , QString const& propmode, QString const& satellite
                  , QString const& sat_mode
                  , QString const& freqRx, QByteArray const& ADIF);

protected:
  void hideEvent (QHideEvent *);

private:
  void loadSettings ();
  void loadComments ();
  void propModeChanged ();
  void commentsChanged(const QString& text);
  void on_addButton_clicked ();

  QScopedPointer<Ui::LogQSO> ui;
  QSettings * m_settings;
  DataDirectories m_data_dirs;
  Bands const * m_bands;
  LoggingPreferences const * m_logging_preferences;
  LogBook * m_log;
  QString m_txPower;
  QString m_comments;
  QString m_comments_temp = "";
  QsoLogData m_data;
  QString m_freqRx;
};

#endif // LogQSO_H
