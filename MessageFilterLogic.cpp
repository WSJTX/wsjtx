#include "MessageFilterLogic.hpp"

#include "MessageFilterRules.hpp"
#include "MessageFilterVisibility.hpp"
#include "Decoder/decodedtext.h"
#include "logbook/logbook.h"
#include "logbook/AD1CCty.hpp"

MessageFilterLogic::FilterResult MessageFilterLogic::evaluateMSK144(const DecodedText& decodedtext, const FilterContext& ctx, LogBook const* logbook)
{
    auto evaluation = MessageFilterRules::evaluateMSK144Text(
      decodedtext.payloadWords().join(' '), decodedtext.fields().sender, ctx);
    auto result = evaluation.result;

    if (result.shouldReturn || !evaluation.filtersApplied) return result;

    QString geographyRule;
    auto const filtered = MessageFilterVisibility::hidesByGeography(decodedtext, ctx,
        [logbook, &ctx] (QString const& deCall) {
            auto const& looked_up = logbook->countries()->lookup(deCall);
            return looked_up.identity(ctx.entityView).abbreviated_name;
        },
        [logbook] (QString const& deCall) {
            return AD1CCty::continent(logbook->countries()->lookup(deCall).continent);
        },
        [logbook, &ctx] (QString const& deCall, QString const& deGrid) {
            bool callB4onBand, countryB4onBand, gridB4onBand, continentB4onBand, CQZoneB4onBand, ITUZoneB4onBand;
            auto const& looked_up = logbook->countries()->lookup(deCall);
            logbook->match(deCall, ctx.mode, deGrid, looked_up, callB4onBand, countryB4onBand, gridB4onBand,
                           continentB4onBand, CQZoneB4onBand, ITUZoneB4onBand, ctx.currentBand);
            return callB4onBand;
        }, &geographyRule);
    if (filtered) {
        result.filtered = true;
        if (result.ruleKey.isEmpty()) result.ruleKey = geographyRule;
    }
    return result;
}
