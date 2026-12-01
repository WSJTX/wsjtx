#include "MessageFilterRules.hpp"

#include "DecodeRules.hpp"

namespace
{
  using SpecOp = SpecialOperatingActivity;
}

MessageFilterRules::Evaluation MessageFilterRules::evaluateMSK144Text(
  QString const& payload, QString const& sender, MessageFilterLogic::FilterContext const& ctx)
{
  Evaluation evaluation;

  QString const filterText = sender.isEmpty() ? QString {"___"} : sender;

  DecodeRules::DecodeContext context;
  context.message_ = payload;
  context.has_payload_word_ = ctx.filtersForWord2;
  context.payload_word_ = filterText;

  if (SpecOp::NONE == ctx.specOp && ctx.alwaysPass
      && DecodeRules::matches_keywords(context, ctx.filtersForWord2, ctx.passKeywords)) {
    return evaluation;
  }

  evaluation.filtersApplied = true;

  if (SpecOp::NONE == ctx.specOp && ctx.blacklisted
      && DecodeRules::matches_keywords(context, ctx.filtersForWord2, ctx.blacklistKeywords)) {
    if (!ctx.bypass) evaluation.result.filtered = true;
    if (!(ctx.filtersForWaitAndPounceOnly || ctx.bypass)) {
      evaluation.result.shouldReturn = true;
      return evaluation;
    }
    if (ctx.pounce && isScoringAutoRespondPolicy (ctx.respondPolicy)) {
      evaluation.result.resetPoints = true;
    }
  } else if (SpecOp::NONE == ctx.specOp && ctx.whitelisted
             && !DecodeRules::matches_keywords(context, ctx.filtersForWord2, ctx.whitelistKeywords)) {
    if (!ctx.bypass) evaluation.result.filtered = true;
    if (!(ctx.filtersForWaitAndPounceOnly || ctx.bypass)) {
      evaluation.result.shouldReturn = true;
      return evaluation;
    }
    if (ctx.pounce && isScoringAutoRespondPolicy (ctx.respondPolicy)) {
      evaluation.result.resetPoints = true;
    }
  }

  return evaluation;
}
