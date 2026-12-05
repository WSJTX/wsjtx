#include "DecodeContextBuilder.hpp"

#include "Decoder/decodedtext.h"
#include "DecodeOperatingContext.hpp"
#include "Radio.hpp"
#include "logbook/AdifQso.hpp"

#include <algorithm>

namespace
{
  QString highlighting_prefix (QString call)
  {
    call = call.toUpper ();
    auto const digit = call.indexOf (QRegularExpression {QStringLiteral ("[0-9]")});
    return digit >= 0 ? call.left (digit + 1) : call.left (1);
  }

}

namespace DecodeRules
{
  namespace
  {
    DecodeContext observation_context (DecodedText const& decoded, DecodeOperatingContext const& operating,
                                       ContextInputs const& inputs)
    {
      DecodeContext result;
      result.message_ = decoded.payload ();
      result.message_.remove ('<').remove ('>');
      result.receiver_id_ = inputs.receiver_id_;
      result.session_id_ = inputs.session_id_;
      result.reception_utc_ = operating.sequenceStart.toUTC ();
      result.observation_utc_ = operating.receptionEnd.toUTC ();
      result.evaluation_utc_ = inputs.evaluation_utc_.toUTC ();
      result.playback_ = operating.diskData;
      result.has_standard_message_ = true;
      result.standard_message_ = decoded.isStandardMessage ();
      result.low_confidence_ = decoded.isLowConfidence ();
      if (result.reception_utc_.isValid ())
        {
          result.receive_period_id_ = result.reception_utc_.toString (Qt::ISODateWithMs);
          result.observation_id_ = result.receive_period_id_ + ':' + result.observation_utc_.toString (Qt::ISODateWithMs)
            + ':' + QString::number (operating.mode.size ())
            + ':' + operating.mode + ':' + QString::number (operating.periodFrequency) + ':' + result.message_;
        }
      return result;
    }
  }

  DecodeContext build_observation (DecodedText const& decoded, DecodeOperatingContext const& operating,
                                   ContextInputs const& inputs)
  {
    auto result = observation_context (decoded, operating, inputs);
    if (!result.standard_message_ || result.low_confidence_ || result.playback_) return result;
    auto const& fields = decoded.fields ();
    if (!Radio::is_callsign (fields.sender) || fields.grid.isEmpty ()) return result;
    CallCandidate sender;
    sender.full_callsign_ = fields.sender.trimmed ().toUpper ();
    sender.grid_ = fields.grid.toUpper ();
    sender.is_target_ = true;
    sender.provenance_[Field::Grid] = {FactSource::Decode, result.observation_id_, result.observation_utc_, static_cast<int> (sender.grid_.size ())};
    result.calls_ << sender;
    return result;
  }

  DecodeContext build_context (DecodedText const& decodedtext,
                               DecodeOperatingContext const& operating,
                               GeographyLookup const& geography,
                               AD1CCty::EntityView entity_view,
                               ContextInputs const& inputs)
  {
    auto result = observation_context (decodedtext, operating, inputs);
    auto const& fields = decodedtext.fields ();
    result.legacy_sender_ = fields.sender;
    result.legacy_exchange_ = fields.grid;
    result.mode_ = operating.mode;
    result.history_mode_ = AdifQso::base_mode (operating.mode);
    if (result.history_mode_ != operating.mode) result.history_submode_ = operating.mode;
    result.band_ = operating.band;
    result.has_rf_frequency_ = operating.periodFrequency > 0;
    result.rf_frequency_hz_ = operating.periodFrequency + decodedtext.frequencyOffset ();
    result.has_audio_frequency_ = true;
    result.audio_frequency_hz_ = decodedtext.frequencyOffset ();
    result.has_snr_ = true;
    result.snr_ = decodedtext.snr ();
    result.has_dt_ = true;
    result.dt_ = decodedtext.dt ();

    for (auto field : {Field::Message, Field::AudioFrequency, Field::SNR, Field::DT, Field::StandardMessage})
      result.provenance_[field] = {FactSource::Decode, {}};
    for (auto field : {Field::Band, Field::Mode, Field::RFFrequency})
      result.provenance_[field] = {FactSource::OperatingContext, {}};

    auto add_candidate = [&] (QString const& call, int start, bool is_cq, bool is_target, QString const& grid = {}) {
      if (start < 0 || !Radio::is_callsign (call)) return;
      auto found = std::find_if (result.calls_.begin (), result.calls_.end (), [start] (auto const& candidate) {
          return candidate.call_start_ == start;
        });
      if (found == result.calls_.end ())
        {
          DecodeRules::CallCandidate candidate;
          candidate.full_callsign_ = call.toUpper ();
          candidate.callsign_ = Radio::base_callsign (call);
          candidate.prefix_ = highlighting_prefix (call);
          candidate.call_start_ = start;
          candidate.call_length_ = call.size ();
          for (auto field : {Field::Callsign, Field::FullCallsign, Field::CallsignPrefix})
            candidate.provenance_[field] = {FactSource::Decode, {}};
          found = result.calls_.insert (result.calls_.end (), candidate);
        }
      found->is_cq_ = found->is_cq_ || is_cq;
      found->is_target_ = found->is_target_ || is_target;
      if (!grid.isEmpty ())
        {
          auto const grid_length = static_cast<int> (grid.size ());
          found->grid_ = grid.toUpper ();
          found->provenance_[Field::Grid] = {FactSource::Decode, {}};
          found->provenance_[Field::ReportedGrid] = {FactSource::Decode, result.observation_id_, result.observation_utc_, grid_length};
          found->grid_start_ = message_token_start (result.message_, grid, start + call.size ());
          if (found->grid_start_ >= 0) found->grid_length_ = grid_length;
        }

    };

    // The same callsign can occupy multiple roles, including the first recipient in a dual reply.
    int next_call = 0;
    auto const locate_call = [&] (QString const& call) {
      auto const start = message_token_start (result.message_, call, next_call);
      if (start >= 0) next_call = start + call.size ();
      return start;
    };
    if (!fields.acknowledgedRecipient.isEmpty ()) locate_call (fields.acknowledgedRecipient);
    add_candidate (fields.destination, locate_call (fields.destination), false, false);
    add_candidate (fields.sender, locate_call (fields.sender), fields.cq, true, fields.grid);

    static QRegularExpression const token_re {QStringLiteral (R"((?<![A-Z0-9/])[A-Z0-9/]{2,}(?![A-Z0-9/]))")};
    auto iterator = token_re.globalMatch (result.message_);
    while (iterator.hasNext ())
      {
        auto const match = iterator.next ();
        auto const token = match.captured ();
        if (Radio::is_callsign (token) && !looks_like_grid_token (token))
          add_candidate (token, match.capturedStart (), false, false);
      }
    if (geography)
      {
        QMap<QString, QString> country_names;
        for (auto& candidate : result.calls_)
          {
            auto const record = geography (candidate.full_callsign_);
            auto const& identity = record.dxcc;
            candidate.has_dxcc_ = !identity.name.isEmpty ();
            candidate.dxcc_entity_ = identity.name;
            candidate.dxcc_prefix_ = identity.primary_prefix;
            candidate.dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, identity.primary_prefix};
            candidate.continent_ = QString::fromLatin1 (AD1CCty::continent (record.continent));
            candidate.cq_zone_ = record.CQ_zone;
            candidate.itu_zone_ = record.ITU_zone;
            for (auto field : {Field::DXCCEntity, Field::DXCCPrefix, Field::Continent, Field::CQZone, Field::ITUZone})
              candidate.provenance_[field] = {FactSource::EntityDatabase, QStringLiteral ("cty.dat")};
            candidate.provenance_[Field::DXCCIdentity] = {FactSource::EntityDatabase, QStringLiteral ("cty.dat")};
            country_names.insert (candidate.full_callsign_, record.identity (entity_view).abbreviated_name);
          }
        result.country_name_ = [country_names] (QString const& call) { return country_names.value (call); };
      }
    if (inputs.subdivision_)
      for (auto& candidate : result.calls_)
        {
          candidate.subdivision_ = inputs.subdivision_ (candidate.full_callsign_);
          if (candidate.subdivision_.valid ())
            candidate.provenance_[Field::Subdivision] = {FactSource::User, inputs.subdivision_source_, result.evaluation_utc_};
        }
    return result;
  }
}
