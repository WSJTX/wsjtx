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
    bool has_receive_payload (DecodedText const& decoded)
    {
      return decoded.hasValidHeader () && !decoded.isTX () && !decoded.payload ().isEmpty ();
    }

    bool resolved_call (QString const& call, DecodedCallState state)
    {
      return (state == DecodedCallState::Literal || state == DecodedCallState::ResolvedHash)
        && Radio::is_callsign (call);
    }

    std::optional<bool> addressed_to_call (DecodedText const& decoded, QString const& operator_call)
    {
      auto const& fields = decoded.fields ();
      if (!has_receive_payload (decoded) || fields.hasMalformedCalls || fields.kind == DECODER_MESSAGE_NONE
          || operator_call.isEmpty ()) return {};
      if (fields.cq || fields.kind == DECODER_MESSAGE_TEXT || fields.kind == DECODER_MESSAGE_BEACON)
        return false;
      if (!fields.completeTail) return {};

      auto const full_call = operator_call.trimmed ().toUpper ();
      auto const base_call = Radio::base_callsign (full_call);
      auto const matches = [&] (QString const& recipient, DecodedCallState state) {
        return (recipient == full_call || recipient == base_call) && resolved_call (recipient, state);
      };
      if (matches (fields.destination, fields.destinationState)
          || matches (fields.acknowledgedRecipient, fields.acknowledgedRecipientState)) return true;
      if (fields.destinationState == DecodedCallState::UnresolvedHash
          || fields.acknowledgedRecipientState == DecodedCallState::UnresolvedHash) return {};
      return false;
    }

    void add_parsed_facts (DecodeContext& context, DecodedText const& decoded, QString const& operator_call)
    {
      auto const& fields = decoded.fields ();
      if (!has_receive_payload (decoded) || fields.hasMalformedCalls || fields.kind == DECODER_MESSAGE_NONE)
        return;

      if (!fields.cq || fields.completeTail)
        {
          context.calling_cq_ = fields.cq;
          context.provenance_[Field::CallingCQ] = {FactSource::Decode, {}};
          context.provenance_[Field::DirectedCQ] = {FactSource::Decode, {}};
          if (fields.cq && fields.destination.startsWith (QLatin1String ("CQ ")))
            context.cq_designator_ = fields.destination.mid (3);
          else if (fields.cq && fields.destination == QLatin1String ("CQDX"))
            context.cq_designator_ = QStringLiteral ("DX");
        }

      context.addressed_to_me_ = addressed_to_call (decoded, operator_call);
      if (context.addressed_to_me_.has_value ())
        context.provenance_[Field::AddressedToMe] = {FactSource::Decode, {}};

      auto const signoff = fields.exchangeKind == DECODER_EXCHANGE_SIGNOFF
        || fields.exchangeKind == DECODER_EXCHANGE_RR73 || fields.kind == DECODER_MESSAGE_DUAL;
      if (!signoff || fields.completeTail)
        {
          context.finishing_qso_ = signoff && !fields.cq;
          context.provenance_[Field::FinishingQso] = {FactSource::Decode, {}};
        }
    }

    void set_geography (CallCandidate& candidate, AD1CCty::Record const& record)
    {
      auto const& identity = record.dxcc;
      candidate.has_dxcc_ = !identity.name.isEmpty ();
      candidate.dxcc_entity_ = identity.name;
      candidate.dxcc_prefix_ = identity.primary_prefix;
      candidate.dxcc_identity_ = {EntityKey::Namespace::CTYPrimaryPrefix, identity.primary_prefix};
      candidate.continent_ = QString::fromLatin1 (AD1CCty::continent (record.continent));
      candidate.cq_zone_ = record.CQ_zone;
      candidate.itu_zone_ = record.ITU_zone;
      for (auto field : {Field::DXCCEntity, Field::DXCCPrefix, Field::DXCCIdentity, Field::Continent, Field::CQZone, Field::ITUZone})
        candidate.provenance_[field] = {FactSource::EntityDatabase, QStringLiteral ("cty.dat")};
    }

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
      result.mode_ = operating.mode;
      result.band_ = operating.band;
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

  bool addressed_to_operator (DecodedText const& decoded, QString const& operator_call)
  {
    return addressed_to_call (decoded, operator_call).value_or (false);
  }

  DecodeContext build_observation (DecodedText const& decoded, DecodeOperatingContext const& operating,
                                   ContextInputs const& inputs)
  {
    auto result = observation_context (decoded, operating, inputs);
    if (!result.standard_message_ || result.low_confidence_ || result.playback_) return result;
    auto const& fields = decoded.fields ();
    if (!resolved_call (fields.sender, fields.senderState)) return result;
    CallCandidate sender;
    sender.full_callsign_ = fields.sender.trimmed ().toUpper ();
    sender.grid_ = fields.grid.toUpper ();
    sender.is_target_ = true;
    if (!sender.grid_.isEmpty ())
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
    result.operator_call_ = operating.receiveCall ();
    result.operator_grid_ = operating.myGrid;
    add_parsed_facts (result, decodedtext, result.operator_call_);
    result.history_mode_ = AdifQso::base_mode (operating.mode);
    if (result.history_mode_ != operating.mode) result.history_submode_ = operating.mode;
    result.has_rf_frequency_ = operating.periodFrequency > 0;
    result.rf_frequency_hz_ = operating.periodFrequency + decodedtext.frequencyOffset ();
    result.has_audio_frequency_ = true;
    result.audio_frequency_hz_ = decodedtext.frequencyOffset ();
    result.has_snr_ = true;
    result.snr_ = decodedtext.snr ();
    result.has_dt_ = decodedtext.hasValidHeader () && !decodedtext.isTX ();
    if (result.has_dt_)
      {
        result.dt_ = decodedtext.dt ();
        for (auto field : {Field::DT, Field::AbsoluteDT})
          result.provenance_[field] = {FactSource::Decode, {}};
      }

    for (auto field : {Field::Message, Field::AudioFrequency, Field::SNR, Field::StandardMessage})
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
    if (geography && inputs.lazy_geography_)
      {
        result.geography_ = [geography] (CallCandidate& candidate) {
          set_geography (candidate, geography (candidate.full_callsign_));
        };
        result.country_name_ = [geography, entity_view] (QString const& call) {
          return geography (call).identity (entity_view).abbreviated_name;
        };
      }
    else if (geography)
      {
        QMap<QString, QString> country_names;
        for (auto& candidate : result.calls_)
          {
            auto const record = geography (candidate.full_callsign_);
            set_geography (candidate, record);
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
