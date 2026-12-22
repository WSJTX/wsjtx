#ifndef DECODE_OBSERVATIONS_HPP
#define DECODE_OBSERVATIONS_HPP

#include "DecodeRules.hpp"

#include <QHash>
#include <map>
#include <utility>

namespace DecodeRules
{
  // Callers clear this live-only store when replacing the receiver session or profile.
  // Sample-completion timestamps and IDs describe the original reception, including redecode.
  class RecentObservationStore final
  {
  public:
    static constexpr int retention_seconds = 600;
    static constexpr int maximum_stations = 4096;

    void clear ()
    {
      entries_.clear ();
      ordered_.clear ();
    }

    int size () const {return entries_.size ();}

    void enrich (DecodeContext& context, bool accept_observations = true)
    {
      for (auto& candidate : context.calls_)
        {
          candidate.recent_grid_.clear ();
          candidate.recent_grid_provenance_ = {};
        }
      if (context.playback_ || !identified (context)) return;
      auto const now = context.evaluation_utc_.toMSecsSinceEpoch ();
      auto const cutoff = now - qint64 {retention_seconds} * 1000;
      while (!ordered_.empty () && ordered_.begin ()->first.first < cutoff)
        erase (ordered_.begin ()->second);

      auto const reception = context.observation_utc_.toMSecsSinceEpoch ();
      if (reception > now || reception < cutoff) return;
      for (auto& candidate : context.calls_)
        {
          auto const call = candidate.full_callsign_.trimmed ().toUpper ();
          if (call.isEmpty ()) continue;
          auto const key = key_for (context, call);
          auto found = entries_.find (key);
          auto const grid = candidate.grid_.trimmed ().toUpper ();
          bool const directly_reported = accept_observations && candidate.is_target_
            && context.has_standard_message_ && context.standard_message_ && !context.low_confidence_
            && candidate.provenance_.value (Field::Grid).source_ == FactSource::Decode
            && valid_grid (grid);
          if (directly_reported
              && (found == entries_.end ()
                  || (reception > found->received_
                      && context.observation_id_ != found->observation_id_)))
            {
              if (found != entries_.end ()) erase (key);
              else if (entries_.size () >= maximum_stations) erase (ordered_.begin ()->second);
              Entry entry;
              entry.grid_ = grid;
              entry.received_ = reception;
              entry.observation_id_ = context.observation_id_;
              entry.order_ = {reception, serial_++};
              entry.provenance_.source_ = FactSource::RecentDecode;
              entry.provenance_.source_id_ = context.receiver_id_ + '/' + context.session_id_ + '/' + context.observation_id_;
              entry.provenance_.observed_at_ = context.observation_utc_.toUTC ();
              entry.provenance_.precision_ = grid.size ();
              auto const receive_context = QStringList {context.band_, context.mode_}.join (QLatin1Char {' '}).trimmed ();
              entry.provenance_.detail_ = receive_context.isEmpty ()
                ? QStringLiteral ("Sender grid decoded in receive period %1").arg (context.receive_period_id_)
                : QStringLiteral ("Sender grid decoded on %1 in receive period %2")
                    .arg (receive_context, context.receive_period_id_);
              ordered_.emplace (entry.order_, key);
              entries_.insert (key, entry);
              found = entries_.find (key);
            }
          if (directly_reported && found != entries_.end () && reception == found->received_
              && context.observation_id_ != found->observation_id_ && grid != found->grid_)
            {
              // A receive period may contain conflicting reports without finer time ordering.
              if (!grid.startsWith (found->grid_))
                found->grid_ = found->grid_.startsWith (grid) ? grid : QString {};
              found->provenance_.precision_ = found->grid_.size ();
              if (!found->conflicting_)
                {
                  found->conflicting_ = true;
                  found->provenance_.detail_ += QStringLiteral (". Reports at the same reception time conflicted. The retained grid uses their shared precision");
                }
            }
          if (found != entries_.end () && found->received_ <= reception)
            {
              candidate.recent_grid_ = found->grid_;
              candidate.recent_grid_provenance_ = found->provenance_;
            }
        }
    }

  private:
    using Order = std::pair<qint64, quint64>;
    struct Entry
    {
      QString grid_;
      qint64 received_ {0};
      QString observation_id_;
      Order order_;
      FactProvenance provenance_;
      bool conflicting_ {false};
    };

    static bool identified (DecodeContext const& context)
    {
      return !context.observation_id_.trimmed ().isEmpty ()
        && !context.receiver_id_.trimmed ().isEmpty ()
        && !context.session_id_.trimmed ().isEmpty ()
        && !context.receive_period_id_.trimmed ().isEmpty ()
        && context.reception_utc_.isValid () && context.observation_utc_.isValid ()
        && context.observation_utc_ >= context.reception_utc_ && context.evaluation_utc_.isValid ();
    }

    static bool valid_grid (QString const& grid)
    {
      static QRegularExpression const expression {
        QStringLiteral ("\\A[A-R]{2}[0-9]{2}(?:[A-X]{2}(?:[0-9]{2})?)?\\z")};
      return expression.match (grid).hasMatch ();
    }

    static QString key_for (DecodeContext const& context, QString const& call)
    {
      return QString::number (context.receiver_id_.size ()) + ':' + context.receiver_id_
        + QString::number (context.session_id_.size ()) + ':' + context.session_id_ + call;
    }

    void erase (QString const& key)
    {
      auto const found = entries_.find (key);
      if (found == entries_.end ()) return;
      ordered_.erase (found->order_);
      entries_.erase (found);
    }

    QHash<QString, Entry> entries_;
    std::map<Order, QString> ordered_;
    quint64 serial_ {0};
  };
}

#endif
