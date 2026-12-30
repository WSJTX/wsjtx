// -*- Mode: C++ -*-
/*
 * From an ADIF file and cty.dat, get a call's DXCC entity and its worked before status
 */

#ifndef LOG_BOOK_H_
#define LOG_BOOK_H_

#include <QObject>
#include <QString>
#include <QScopedPointer>

#include "WorkedBefore.hpp"
#include "SpecialOperatingActivity.hpp"
#include "models/FoxLog.hpp"

class Bands;
class HistorySettingsStore;
class QByteArray;
class QDateTime;
class CabrilloLog;
class Multiplier;

class LogBook final
  : public QObject
{
  Q_OBJECT

public:
  explicit LogBook (HistorySettingsStore const * history_settings,
                    Bands const * bands = nullptr,
                    FoxLog::StationIdentityProvider station_identity = {});
  ~LogBook ();
  QString const& path () const {return worked_before_.path ();}
  QString const& load_status () const {return worked_before_.load_status ();}
  QString const& load_errors () const {return worked_before_.load_errors ();}
  bool add (QString const& call
            , QString const& grid
            , QString const& band
            , QString const& mode
            , QByteArray const& ADIF_record);
  AD1CCty const * countries () const {return worked_before_.countries ();}
  // Call worked on band (any mode; any band if band is empty), counting only
  // QSOs made on one of days (UTC) when the set is not empty.
  bool call_worked_on_band (QString const& call, QString const& band, QSet<QDate> const& days) const
  {
    return worked_before_.call_worked_on_days (call, QString {}, band, days);
  }
  // Number of different calls worked on band (any mode), as above.
  int calls_worked_on_band (QString const& band, QSet<QDate> const& days) const
  {
    return worked_before_.calls_worked_on_days (band, days);
  }
  WorkedBefore::HistorySnapshot history_snapshot () const {return worked_before_.history_snapshot ();}
  void rescan ();
  bool erase_log () {return worked_before_.erase_log ();}
  void match (QString const& call, QString const& mode, QString const& grid,
              AD1CCty::Record const&, bool& callB4, bool& countryB4,
              bool &gridB4, bool &continentB4, bool& CQZoneB4, bool& ITUZoneB4,
              QString const& currentBand = QString {}) const;
  QByteArray QSOToADIF (QString const& hisCall, QString const& hisGrid, QString const& mode,
                        QString const& rptSent, QString const& rptRcvd, QDateTime const& dateTimeOn,
                        QDateTime const& dateTimeOff, QString const& band, QString const& comments,
                        QString const& name, QString const& strDialFreq, QString const& myCall,
                        QString const& m_myGrid, QString const& m_txPower, QString const& operator_call,
                        QString const& xSent, QString const& xRcvd, QString const& propmode,
                        QString const& satellite, QString const& satmode, QString const& freqRx,
                        SpecialOperatingActivity activity);

  QString const cty_version() const;

  Q_SIGNAL void finished_loading (int worked_before_record_count, QString const cty_version, QString const& error) const;
  Q_SIGNAL void loading_started () const;
  Q_SIGNAL void adif_status (QString const& message, QString const& details) const;

  CabrilloLog * contest_log ();
  Multiplier const * multiplier () const;
  FoxLog * fox_log ();

private:
  HistorySettingsStore const * history_settings_;
  Bands const * bands_;
  FoxLog::StationIdentityProvider station_identity_;
  WorkedBefore worked_before_;
  QScopedPointer<CabrilloLog> contest_log_;
  QScopedPointer<Multiplier> mutable multiplier_;
  QScopedPointer<FoxLog> fox_log_;
};

#endif
