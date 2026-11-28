#ifndef HEARD_BY_REPORT_HPP__
#define HEARD_BY_REPORT_HPP__

#include <QByteArray>
#include <QString>

//
// HeardByReport - one reception report: a station heard by a receiver.
//
struct HeardByReport
{
  enum class Source {PskReporter, LiveCq};

  QString sender;             // the station that was heard
  QString sender_grid;
  QString receiver;
  QString locator;            // receiver's locator
  QString mode;               // as the source names it ("Q65", "Q65-60B")
  quint64 frequency {0};      // Hz
  int snr {0};
  qint64 when {0};            // epoch seconds
  QString sked;               // LiveCQ's own skedfreq, rxfreq and dt, as the feed gives them
  QString rx_offset;
  QString dt;
  qint64 id {0};              // PSK Reporter: receiver, time, frequency and sender; LiveCQ: receiver, time,
                              // sender, mode and band (not the audio offset)
  Source source {Source::PskReporter};

  // The same report seen twice (a reconnect, say) gets the same id.
  static qint64 id_of (QString const& receiver, qint64 when, quint64 frequency, QString const& sender = {})
  {
    // FNV-1a over the values
    quint64 h = 1469598103934665603ULL;
    auto mix = [&h] (QByteArray const& bytes) {
      for (char c : bytes)
        {
          h ^= static_cast<quint8> (c);
          h *= 1099511628211ULL;
        }
    };
    mix (receiver.toUtf8 ());
    if (!sender.isEmpty ()) mix ("|" + sender.toUtf8 ());
    mix ("|" + QByteArray::number (when) + "|" + QByteArray::number (frequency));
    h &= (1ULL << 52) - 1;
    return h ? static_cast<qint64> (h) : 1;
  }
};

#endif
