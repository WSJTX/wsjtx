#ifndef DECODE_CONTEXT_BUILDER_HPP
#define DECODE_CONTEXT_BUILDER_HPP

#include "DecodeRules.hpp"
#include "logbook/AD1CCty.hpp"

class DecodedText;
struct DecodeOperatingContext;

namespace DecodeRules
{
  using GeographyLookup = std::function<AD1CCty::Record (QString const&)>;

  struct ContextInputs final
  {
    QString receiver_id_;
    QString session_id_;
    QDateTime evaluation_utc_;
    // Only current, independently qualified location evidence belongs here.
    std::function<SubdivisionKey (QString const&)> subdivision_;
    QString subdivision_source_;
    bool lazy_geography_ {false};
  };

  bool addressed_to_operator (DecodedText const&, QString const& operator_call);

  // Build facts from the receive context, keeping DXCC identity independent of the display view.
  DecodeContext build_context (DecodedText const&, DecodeOperatingContext const&,
                               GeographyLookup const& = {},
                               AD1CCty::EntityView = AD1CCty::EntityView::DXCC,
                               ContextInputs const& = {});

  // Sender-only evidence for ingestion before visibility filtering.
  DecodeContext build_observation (DecodedText const&, DecodeOperatingContext const&,
                                   ContextInputs const&);
}

#endif
