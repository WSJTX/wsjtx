#include "MessageFilterVisibility.hpp"

#include "DecodeOutputPlan.hpp"
#include "Decoder/decodedtext.h"

namespace MessageFilterVisibility
{
  bool hidesByGeography (const DecodedText& decodedtext,
                         const MessageFilterLogic::FilterContext& ctx,
                         std::function<QString (QString const&)> const& countryName,
                         std::function<QString (QString const&)> const& continent,
                         std::function<bool (QString const&, QString const&)> const& workedBeforeOnBand,
                         QString * ruleKey)
  {
    if (!(ctx.hideTerritory1 || ctx.hideTerritory2 || ctx.hideTerritory3 || ctx.hideTerritory4 ||
          ctx.hideB4 || ctx.hideEU || ctx.hideAS || ctx.hideNA || ctx.hideSA || ctx.hideAF ||
          ctx.hideOC || ctx.hideAN)) return false;

    DecodeOutputPlan::VisibilityFilterContext visibility;
    visibility.bypass = ctx.bypass;
    visibility.hideTerritory1 = ctx.hideTerritory1;
    visibility.hideTerritory2 = ctx.hideTerritory2;
    visibility.hideTerritory3 = ctx.hideTerritory3;
    visibility.hideTerritory4 = ctx.hideTerritory4;
    visibility.territory1 = ctx.territory1;
    visibility.territory2 = ctx.territory2;
    visibility.territory3 = ctx.territory3;
    visibility.territory4 = ctx.territory4;
    visibility.hideWorkedBefore = ctx.hideB4;
    visibility.hideEurope = ctx.hideEU;
    visibility.hideAsia = ctx.hideAS;
    visibility.hideNorthAmerica = ctx.hideNA;
    visibility.hideSouthAmerica = ctx.hideSA;
    visibility.hideAfrica = ctx.hideAF;
    visibility.hideOceania = ctx.hideOC;
    visibility.hideAntarctica = ctx.hideAN;
    visibility.countryName = countryName;
    visibility.continent = continent;
    visibility.workedBeforeOnBand = workedBeforeOnBand;

    auto const decision = DecodeOutputPlan::decideVisibilityFilter(decodedtext, visibility);
    if (ruleKey) *ruleKey = decision.ruleKey;
    return decision.filtered;
  }
}
