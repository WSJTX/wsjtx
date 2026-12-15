#include "DecodeOutputPlan.hpp"

#include "DecodeRuleActions.hpp"
#include "Radio.hpp"

#include <memory>
#include "qt_helpers.hpp"

#include <QRegularExpression>
#include <QStringView>
#include <QtMath>

#include <cstring>

namespace
{
  using Action = DecodeOutputPlan::Action;
  using ActionKind = DecodeOutputPlan::ActionKind;
  using SpecOp = SpecialOperatingActivity;

  bool isResolvedCall(QString const& call, DecodedCallState state)
  {
    return !call.isEmpty() && call != "..."
      && (state == DecodedCallState::Literal || state == DecodedCallState::ResolvedHash);
  }

  bool isFoxRecipient(DecodedMessageFields const& fields, QString const& myCall)
  {
    return !myCall.isEmpty() && (fields.destination == myCall
      || fields.destination == Radio::base_callsign(myCall) || fields.destination == "DE");
  }

  bool isFoxReport(DecodedText const& message)
  {
    auto const& fields = message.fields();
    if (!message.hasValidHeader() || message.modeMarker() != "~" || message.isTX() || fields.hasMalformedCalls
        || !fields.acknowledgedRecipient.isEmpty() || fields.payloadWords.size() != 3
        || !isResolvedCall(fields.destination, fields.destinationState)
        || !isResolvedCall(fields.sender, fields.senderState)
        || !fields.completeTail || !fields.reportPresent
        || fields.exchangeKind != DECODER_EXCHANGE_RREPORT) return false;
    return true;
  }

  bool involvesCall(DecodedText const& message, QString const& call)
  {
    if (call.isEmpty()) return false;
    auto const& fields = message.fields();
    return fields.destination == call || fields.sender == call || fields.acknowledgedRecipient == call;
  }

  bool containsCallPair(DecodedText const& message, QString const& first, QString const& second)
  {
    if (first.isEmpty() || second.isEmpty()) return false;
    auto const& words = message.payloadWords();
    for (int index = 1; index < words.size(); ++index) {
      if (words[index - 1] == first && words[index] == second) return true;
    }
    return false;
  }

  void appendAction(QVector<Action>& actions, ActionKind kind, QString text = QString {})
  {
    actions.append(Action {kind, text});
  }

  bool isFalseDecode(DecodedText const& decoded, DecodeOutputPlan::PreparationContext const& context,
                     QString& reason)
  {
    auto const& fields = decoded.fields();
    auto const& annotations = decoded.annotations();
    auto const message = decoded.payload();
    auto const& words = decoded.payloadWords();
    bool const rogerExchange = words.contains("R");
    auto const ap = context.displayPoints && annotations.ap == 7 ? 0 : annotations.ap;
    bool const rejectA7 = ap == 7 && !context.diskData
      && (context.noA7Decodes || (SpecOp::NONE != context.specOp
          && !rogerExchange && !words.contains("RR73") && !fields.cq));
    if (rejectA7) {
      reason = "a7 decode rejected";
      return true;
    }

    bool const earlyMode = SpecOp::NONE == context.specOp
      || (context.multithreadFt8 && context.ft8DecoderStart < 2);
    auto const duplicateKey = DecodeOutputPlan::duplicateKey(decoded);
    bool const duplicate = context.mode == "FT8"
      && ((context.multithreadFt8 && context.ft8DecoderStart < 2)
          || context.nominalFrequency > 45000000)
      && !duplicateKey.isEmpty() && context.earlyDecodeKeys.contains(duplicateKey);
    bool const rover = fields.destination.endsWith("/R") || fields.sender.endsWith("/R");
    bool const portable = fields.destination.endsWith("/P") || fields.sender.endsWith("/P");
    bool const unresolved = fields.destination == "..." || fields.sender == "..."
      || fields.acknowledgedRecipient == "...";
    bool const dual = !fields.acknowledgedRecipient.isEmpty() || message.contains(';');
    bool const twoHashes = (fields.destinationState == DecodedCallState::ResolvedHash
                           || fields.destinationState == DecodedCallState::UnresolvedHash)
      && (fields.senderState == DecodedCallState::ResolvedHash
          || fields.senderState == DecodedCallState::UnresolvedHash);
    bool const suspiciousLowSnr = SpecOp::NONE == context.specOp && decoded.snr() < -12
      && (twoHashes || (fields.destination.endsWith("/P") && fields.sender.endsWith("/P"))
          || (fields.destination.endsWith("/R") && fields.sender.endsWith("/R"))
          || (rover && annotations.lowConfidence) || (dual && rogerExchange));
    if (earlyMode && (duplicate || suspiciousLowSnr)) {
      reason = duplicate ? "early duplicate rejected" : "suspicious low-SNR decode rejected";
      return true;
    }

    bool const timingShape = qAbs(decoded.dt()) >= 2.0f;
    bool const suspiciousShape = (portable && rogerExchange) || (dual && rover)
      || (dual && portable) || (unresolved && rogerExchange)
      || (unresolved && portable) || (unresolved && dual)
      || message.contains(QRegularExpression {"\\w\\w\\w\\w\\w\\w\\w\\w"})
      || message.contains(QRegularExpression {"\\d\\d\\d \\d\\d\\d"})
      || timingShape;
    bool const reduceFalseDecode = SpecOp::NONE == context.specOp && context.reduceFalseDecodes
      && context.mode == "FT8"
      && ((suspiciousShape && decoded.snr() < -15)
          || ((rover || rogerExchange) && decoded.snr() < -18)
          || ((unresolved || dual || (annotations.lowConfidence && ap)
               || rover || rogerExchange || decoded.snr() < -20) && timingShape));
    if (reduceFalseDecode) {
      reason = "reduce-false-decodes rule rejected line";
      return true;
    }
    return false;
  }

  bool shouldResetScores(DecodeOutputPlan::KeywordFilterContext const& context)
  {
    return context.pounce && isScoringAutoRespondPolicy (context.respondPolicy);
  }
}

namespace DecodeOutputPlan
{
  QString duplicateKey(DecodedText const& message)
  {
    return message.hasValidHeader() && !message.fields().hasMalformedCalls
      ? message.payloadWords().join(' ') : QString {};
  }

  PreparedLine prepareLine(QByteArray const& rawLine, PreparationContext const& context)
  {
    PreparedLine result;
    result.rawLine = rawLine;
    result.normalizedLine = rawLine;

    if (context.qsyEnabled) appendAction(result.actions, ActionKind::ShowQsyMessage,
                                         QString {rawLine});
    if (auto p = std::strpbrk(result.normalizedLine.constData(), "\n\r")) {
      result.normalizedLine = result.normalizedLine.left(p - result.normalizedLine.constData());
    }
    DecodedText const rawMessage {QString::fromUtf8(result.normalizedLine), context.mode};
    if (context.mode == "FT8" && context.specOp == SpecOp::FOX
        && context.activeStationsAvailable
        && (!context.activeStationsWantedOnly
            || involvesCall(rawMessage, context.myCall))) {
      appendAction(result.actions, ActionKind::AccumulateFoxActivity, QString {rawLine});
    }

    if (context.displayPoints && rawMessage.annotations().ap == 7) {
      auto const position = result.normalizedLine.lastIndexOf("a7");
      if (position >= 0) result.normalizedLine.replace(position, 2, "  ");
    }

    if (context.mode.startsWith("FST4")) {
      auto const spreadText = result.normalizedLine.mid(64, 6).trimmed();
      if (!spreadText.isEmpty()) {
        result.frequencySpread = spreadText.toFloat(&result.haveFrequencySpread);
        result.normalizedLine = result.normalizedLine.left(64);
      }
      if (context.mode == "FST4W" && context.noOwnCall
          && involvesCall(rawMessage, context.myCall)) {
        result.disposition = LineDisposition::Ignore;
        result.reason = "FST4W own-call decode ignored";
        return result;
      }
    }

    // Batch completion must bypass decode-only filtering.
    if (result.normalizedLine.indexOf("<DecodeFinished>") >= 0) {
      result.disposition = LineDisposition::Finish;
      // decoder.f90 emits nsynced, ndecoded, and navg0 after the marker;
      // Q65 packs single/averaged counts as 1000*n0+n1.
      result.batchHasDecodes = result.normalizedLine.mid(20, 4).toInt() > 0;
      int const length = result.normalizedLine.trimmed().size();
      int const packedCounts = result.normalizedLine.trimmed().mid(length - 7).toInt();
      result.q65SingleDecodes = packedCounts / 1000;
      result.q65AveragedDecodes = packedCounts % 1000;
      return result;
    }

    result.decodedOriginal = QString::fromUtf8(result.normalizedLine.constData());
    result.originalMessage = result.decodedOriginal == rawMessage.string()
      ? rawMessage : DecodedText {result.decodedOriginal, context.mode};
    result.decodedForLogic = result.decodedOriginal;
    if (rawMessage.payload().startsWith("TU; ")) {
      auto const position = result.decodedForLogic.indexOf(rawMessage.payload());
      if (position >= 0) result.decodedForLogic.remove(position, 4);
    }
    result.logicMessage = result.decodedForLogic == rawMessage.string()
      ? rawMessage : DecodedText {result.decodedForLogic, context.mode};
    if (isFalseDecode(result.logicMessage, context, result.reason)) {
      result.disposition = LineDisposition::Ignore;
      return result;
    }

    if (context.mode != "FT8" && context.mode != "FT4" && !context.mode.startsWith("FST4")
        && context.mode != "Q65") {
      // Expand legacy 22-character payloads to the 37-character display layout.
      result.normalizedLine = result.normalizedLine.left(44) + "              "
        + result.normalizedLine.mid(44);
    }
    QString const actionLine = QString::fromUtf8(result.normalizedLine.constData());

    if (context.mode == "JT4" || context.mode == "JT65" || context.mode == "Q65") {
      result.averageCount = result.logicMessage.annotations().averageCount;
      result.averaged = result.averageCount >= 2;
    }
    appendAction(result.actions, ActionKind::IncrementDecodeCount);
    appendAction(result.actions, ActionKind::WriteAll, actionLine.trimmed());
    if (context.mode == "FST4W") {
      appendAction(result.actions, ActionKind::UploadWsprSpot, actionLine);
    }
    if (!result.averaged && !(context.mode == "FT8" && context.specOp == SpecOp::FOX)
        && (context.mode == "FT4" || context.mode == "FT8") && context.displayPoints
        && result.logicMessage.isStandardMessage()) {
      appendAction(result.actions, ActionKind::UpdateArrlActivity);
    }
    return result;
  }

  ExperimentalFilterDecision decideExperimentalFilter(DecodedText const& message,
                                                      ExperimentalFilterContext const& context)
  {
    ExperimentalFilterDecision decision;
    decision.filtered = context.alreadyFiltered;
    if (context.mode != "FT8" || context.multithreadFt8 || !context.reduceFalseDecodes
        || message.snr() >= -20) return decision;

    auto const& fields = message.fields();
    auto const payload = message.payload();
    QString deCall = fields.sender;
    QStringList words = message.payloadWords();
    for (auto& word : words) {
      word = word.replace("/P", "").replace("/R", "").replace("/QRP", "").replace("/5W", "");
    }

    bool notInAllCallsigns = deCall != "TNX" && deCall != "73" && deCall != "GL"
      && deCall != "HNY" && deCall != "TU" && !deCall.left(4).contains("/")
      && !payload.contains("<...>") && !context.allCallsigns.contains(deCall);
    if (!words.isEmpty() && !context.allCallsigns.contains(words[0])
        && !(fields.cq || words.contains("TNX") || payload.contains("...")
             || words.contains("HNY") || words.contains("QSY") || words.contains("73")
             || words.contains("GL") || words.contains("PSE") || payload.contains("/"))) {
      notInAllCallsigns = true;
    }
    if (!notInAllCallsigns) return decision;

    deCall = deCall.replace("<", "").replace(">", "").replace("/P", "").replace("/R", "")
      .replace("/QRP", "").replace("/5W", "");
    auto const plausiblePrefix = [] (QString const& word) {
      return word.left(3).contains(QRegularExpression {"\\w\\d\\w"})
        || word.left(3).contains(QRegularExpression {"\\d\\w\\d"})
        || word.left(3).contains(QRegularExpression {"\\w\\w\\d"});
    };
    if (deCall != "TNX" && deCall != "73" && deCall != "GL" && deCall != "HNY"
        && !(plausiblePrefix(deCall) || deCall.left(4).contains("/")
             || payload.contains("<...>"))) {
      decision.filtered = true;
      decision.reason = "experimental FT8 callsign filter";
    }
    if (!words.isEmpty() && words[0] != "CQ" && words[0] != "TNX" && words[0] != "73 "
        && words[0] != "HNY" && words[0] != "QSY" && words[0] != "PSE"
        && !(plausiblePrefix(words[0]) || payload.contains("/")
             || payload.contains("<...>"))) {
      decision.filtered = true;
      decision.reason = "experimental FT8 payload filter";
    }
    return decision;
  }

  KeywordFilterDecision decideKeywordFilter(DecodedText const& message,
                                            KeywordFilterContext const& context)
  {
    KeywordFilterDecision decision;
    decision.filtered = context.alreadyFiltered;
    QString const text = message.payloadWords().join(' ');

    QString selectedWord;
    if (context.filterBySecondWord) {
      selectedWord = message.fields().sender;
      if (selectedWord.isEmpty()) selectedWord = "___";
    }
    decision.selectedWord = selectedWord;

    DecodeRules::DecodeContext decodeContext;
    decodeContext.message_ = text;
    decodeContext.has_payload_word_ = context.filterBySecondWord;
    decodeContext.payload_word_ = selectedWord;

    decision.alwaysPassed = context.specOp == SpecOp::NONE && context.alwaysPass
      && DecodeRules::matches_keywords (decodeContext, context.filterBySecondWord, context.passKeywords);
    if (decision.alwaysPassed) return decision;

    bool rejectedByList = false;
    if ((context.specOp == SpecOp::NONE || context.specOp == SpecOp::HOUND)
        && context.blacklistEnabled
        && DecodeRules::matches_keywords (decodeContext, context.filterBySecondWord, context.blacklistKeywords)) {
      rejectedByList = true;
      decision.reason = "blacklist matched";
      decision.ruleKey = QStringLiteral ("Blacklisted");
    } else if ((context.specOp == SpecOp::NONE || context.specOp == SpecOp::HOUND)
               && context.whitelistEnabled) {
      decision.whitelistMatched = DecodeRules::matches_keywords (decodeContext, context.filterBySecondWord, context.whitelistKeywords);
      if (!decision.whitelistMatched) {
        rejectedByList = true;
        decision.reason = "whitelist did not match";
        decision.ruleKey = QStringLiteral ("Whitelisted");
      }
    }
    if (rejectedByList) {
      if (!context.bypass) decision.filtered = true;
      if (!context.waitAndPounceOnly && !context.bypass) {
        decision.continueProcessing = false;
        return decision;
      }
      if (shouldResetScores(context)) decision.resetPounceScores = true;
    }
    return decision;
  }

  bool ignoreListContains (QStringView entries, QStringView callsign)
  {
    if (callsign.isEmpty ()) return false;
    while (!entries.isEmpty ())
      {
        auto const comma = entries.indexOf (QLatin1Char (','));
        if (comma < 0) return entries.trimmed () == callsign;
        if (entries.left (comma).trimmed () == callsign) return true;
        entries = entries.mid (comma + 1);
      }
    return false;
  }

  bool workedRecentlyInTxLog (QString const& txLog, QString const& sender, QDate const& today, bool includeYesterday)
  {
    if (!today.isValid ()) return false;
    return workedRecentlyInTxLog (txLog, sender, today.toString (Qt::ISODate),
                                  today.addDays (-1).toString (Qt::ISODate), includeYesterday);
  }

  SelectionExclusions selectionExclusions (QString const& sender, bool workedOnBand,
                                           SelectionFilterContext const& context)
  {
    if (sender.isEmpty ()) return {};
    return {
      context.ignoreListed && ignoreListContains (context.ignoreList, sender),
      context.ignoreWorkedOnBand && !context.bypass && workedOnBand,
      context.ignoreWorkedToday && workedRecentlyInTxLog (context.txLog, sender, context.todayUtc, context.includeYesterday)
    };
  }

  VisibilityFilterDecision decideVisibilityFilter(DecodedText const& message,
                                                  VisibilityFilterContext const& context)
  {
    VisibilityFilterDecision decision;
    decision.filtered = context.alreadyFiltered;
    if (context.bypass) return decision;

    auto const& deCall = message.fields().sender;
    auto const& deGrid = message.fields().grid;

    QString const geography_reason = QStringLiteral ("geography or worked-before filter");
    if (!context.alwaysPassed && context.countryName) {
      auto const territory1 = context.hideTerritory1 && !context.territory1.isEmpty();
      auto const territory2 = context.hideTerritory2 && !context.territory2.isEmpty();
      auto const territory3 = context.hideTerritory3 && !context.territory3.isEmpty();
      auto const territory4 = context.hideTerritory4 && !context.territory4.isEmpty();
      if (territory1 || territory2 || territory3 || territory4) {
        auto const country = context.countryName(deCall);
      if (territory1 && country.contains(context.territory1)) decision.ruleKey = QStringLiteral ("HideTerritory1");
      else if (territory2 && country.contains(context.territory2)) decision.ruleKey = QStringLiteral ("HideTerritory2");
      else if (territory3 && country.contains(context.territory3)) decision.ruleKey = QStringLiteral ("HideTerritory3");
      else if (territory4 && country.contains(context.territory4)) decision.ruleKey = QStringLiteral ("HideTerritory4");
      if (!decision.ruleKey.isEmpty ()) {
        decision.filtered = true;
        decision.reason = geography_reason;
        return decision;
      }
      }
    }
    bool const usesContinent = context.hideEurope || context.hideAsia
      || context.hideNorthAmerica || context.hideSouthAmerica || context.hideAfrica
      || context.hideOceania || context.hideAntarctica;

    DecodeRules::DecodeContext decodeContext;
    decodeContext.message_ = message.string();
    DecodeRules::CallCandidate candidate;
    candidate.full_callsign_ = deCall;
    candidate.callsign_ = deCall;
    candidate.grid_ = deGrid;
    candidate.is_target_ = true;
    candidate.call_start_ = 0;
    candidate.call_length_ = deCall.size();
    if (!context.alwaysPassed && usesContinent && context.continent) {
      candidate.continent_ = context.continent(deCall);
      candidate.has_dxcc_ = true;
    }
    decodeContext.calls_ << candidate;
    if (context.workedBeforeOnBand) decodeContext.worked_before_ = context.workedBeforeOnBand;
    bool const resolvedSender = isResolvedCall(deCall, message.fields().senderState);
    if (context.hideIgnored && resolvedSender)
      decodeContext.ignored_ = [&context] (QString const& call) {
        return ignoreListContains (context.ignoreList, call);
      };
    if (context.hideWorkedToday && resolvedSender)
      decodeContext.worked_today_ = [&context] (QString const& call) {
        return workedRecentlyInTxLog(context.txLog, call, context.today, context.yesterday,
                                     context.includeYesterday);
      };

    QList<DecodeRules::PolicyRule> rules;
    QStringList reasons;
    auto addHide = [&] (QString const& id, DecodeRules::Field field, DecodeRules::Operator operation,
                        QStringList const& values, bool case_sensitive, QString const& reason) {
      DecodeRules::PolicyRule rule;
      rule.definition_.id_ = id;
      rule.definition_.mode_ = DecodeRules::PatternMode::Structured;
      rule.definition_.case_sensitive_ = case_sensitive;
      DecodeRules::Condition condition;
      condition.field_ = field;
      condition.operator_ = operation;
      condition.values_ = values;
      condition.role_ = DecodeRules::CallRole::Target;
      rule.definition_.conditions_ << condition;
      DecodeRules::PolicyAction action;
      action.id_ = QStringLiteral ("hide");
      action.target_ = QStringLiteral ("decode-pane");
      action.kind_ = DecodeRules::PolicyActionKind::SuppressVisibility;
      rule.actions_ << action;
      rules << rule;
      reasons << reason;
    };

    if (!context.alwaysPassed) {
      if (context.hideWorkedBefore && context.workedBeforeOnBand)
        addHide("HideB4", DecodeRules::Field::WorkedBefore, DecodeRules::Operator::EqualsAny, {"true"}, false, geography_reason);
      if (usesContinent && context.continent) {
        if (context.hideEurope) addHide("HideEU", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"EU"}, true, geography_reason);
        if (context.hideAsia) addHide("HideAS", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"AS"}, true, geography_reason);
        if (context.hideNorthAmerica) addHide("HideNA", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"NA"}, true, geography_reason);
        if (context.hideSouthAmerica) addHide("HideSA", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"SA"}, true, geography_reason);
        if (context.hideAfrica) addHide("HideAF", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"AF"}, true, geography_reason);
        if (context.hideOceania) addHide("HideOC", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"OC"}, true, geography_reason);
        if (context.hideAntarctica) addHide("HideAN", DecodeRules::Field::Continent, DecodeRules::Operator::EqualsAny, {"AN"}, true, geography_reason);
      }
    }
    if (context.hideIgnored)
      addHide("HideIgnored", DecodeRules::Field::Ignored, DecodeRules::Operator::EqualsAny, {"true"}, false, QStringLiteral ("ignore-list filter"));
    if (context.hideWorkedToday)
      addHide("HideToday", DecodeRules::Field::WorkedToday, DecodeRules::Operator::EqualsAny, {"true"}, false, QStringLiteral ("recently-worked filter"));

    if (rules.isEmpty()) return decision;
    thread_local QList<DecodeRules::PolicyRule> cachedRules;
    thread_local std::unique_ptr<DecodeRules::PolicySet> compiledRules;
    if (!compiledRules || cachedRules != rules) {
      cachedRules = rules;
      compiledRules.reset(new DecodeRules::PolicySet {rules});
    }
    auto const plan = compiledRules->evaluate(decodeContext, false);
    if (plan.valid() && !plan.decisions_.isEmpty()) {
      decision.filtered = true;
      auto const index = plan.decisions_.first().match_.rule_index_;
      if (index >= 0 && index < reasons.size()) {
        decision.reason = reasons.at(index);
        decision.ruleKey = plan.decisions_.first().match_.rule_id_;
      }
    }
    return decision;
  }

  bool workedRecentlyInTxLog(QString const& txLog, QString const& call,
                             QString const& today, QString const& yesterday,
                             bool includeYesterday)
  {
    if (txLog.isEmpty() || call.isEmpty() || call == QLatin1String {"..."}) return false;
    QString const timeAndCall = QStringLiteral (",[0-9]{2}:[0-9]{2}:[0-9]{2},")
      + QRegularExpression::escape(call) + QLatin1Char (',');
    auto matchesDate = [&] (QString const& date) {
      if (date.isEmpty()) return false;
      return txLog.contains(QRegularExpression {QRegularExpression::escape(date) + timeAndCall});
    };
    return matchesDate(today) || (includeYesterday && matchesDate(yesterday));
  }

  bool shouldDisplayLeft(bool averaged, QString const& mode, SpecOp specOp, bool filtered,
                         bool filtersForWaitAndPounceOnly)
  {
    return !averaged && !(mode == "FT8" && specOp == SpecOp::FOX)
      && (!filtered || filtersForWaitAndPounceOnly);
  }

  RoutingDecision decideRouting(DecodedText const& originalMessage, DecodedText const& displayMessage,
                                bool averaged, RoutingContext const& context)
  {
    RoutingDecision decision;
    if (!displayMessage.hasValidHeader()) return decision;
    bool displayRight = averaged;
    int const audioFrequency = displayMessage.frequencyOffset();
    auto const& fields = displayMessage.fields();
    if (context.mode == "FT8" || context.mode == "FT4" || context.mode == "FST4"
        || context.mode == "Q65") {
      int const tolerance = context.mode == "Q65" ? context.q65Tolerance : 10;
      if (!fields.sender.isEmpty() && !fields.hasMalformedCalls) {
        decision.forUs = !context.myCall.isEmpty()
          && (fields.destination == context.myCall || fields.acknowledgedRecipient == context.myCall);
        if (context.specOp == SpecOp::FOX) {
          decision.forUs = isFoxRecipient(fields, context.myCall);
        } else if (fields.destination == "DE" && context.myCall == context.baseCall
                   && qAbs(context.rxFrequency - audioFrequency) <= tolerance) {
          decision.forUs = true;
        }
        if (context.specOp == SpecOp::FOX && decision.forUs
            && isFoxReport(displayMessage)) {
          displayRight = true;
        }
        if (context.specOp != SpecOp::FOX
            && (decision.forUs || qAbs(audioFrequency - context.wideGraphRxFrequency) <= 10)) {
          displayRight = true;
        }
        if (context.specOp == SpecOp::HOUND && !decision.forUs) displayRight = false;
        decision.competingFoxReport = context.specOp == SpecOp::FOX && audioFrequency < 1000
          && !decision.forUs && isFoxReport(displayMessage);
      }
    } else if (qAbs(audioFrequency - context.wideGraphRxFrequency) <= 10
               && !context.enableVhfFeatures) {
      displayRight = true;
    }
    if (context.mode == "Q65" && !averaged
        && !involvesCall(displayMessage, context.baseCall)) displayRight = false;
    if ((context.mode == "JT4" || context.mode == "Q65" || context.mode == "JT65")
        && involvesCall(displayMessage, context.baseCall) && context.includeAveragingVisible
        && !context.includeAveraging) displayRight = true;
    // Keep messages involving our base call and current QSO partner in the Rx
    // Frequency pane even when they are outside the passband.
    if ((context.mode == "FT8" || context.mode == "FT4") && context.specOp != SpecOp::FOX
        && containsCallPair(originalMessage, context.baseCall, context.hisCall)) {
      displayRight = true;
    }

    decision.displayRight = displayRight && !context.blockRightDisplay;
    return decision;
  }

  FoxReportDecision decideFoxReport(DecodedText const& message, FoxReportContext const& context)
  {
    FoxReportDecision decision;
    auto const& fields = message.fields();
    if (!isFoxReport(message)) {
      decision.reason = "message is not a resolved Fox acknowledgement";
      return decision;
    }
    if (!isFoxRecipient(fields, context.myCall)) {
      decision.reason = "Fox acknowledgement is addressed to another station";
      return decision;
    }
    if (context.activeHounds.contains(fields.sender)) {
      decision.houndCall = fields.sender;
    } else if (!fields.sender.contains('/')) {
      for (auto const& hound : context.activeHounds) {
        if (hound.contains('/') && Radio::base_callsign(hound) == fields.sender) {
          if (!decision.houndCall.isEmpty()) {
            decision.houndCall.clear();
            decision.reason = "Fox acknowledgement has an ambiguous Hound base call";
            return decision;
          }
          decision.houndCall = hound;
        }
      }
    }
    if (decision.houndCall.isEmpty()) {
      decision.reason = "Fox acknowledgement has no active Hound";
      return decision;
    }
    decision.report = fields.exchange.mid(1);
    return decision;
  }

  bool shouldPostPsk(QString const& mode, SpecOp specOp, bool superFox,
                     bool standardMessage, bool bandPostingAllowed)
  {
    bool const modeAllowed = mode != "FT8" || specOp != SpecOp::HOUND || superFox;
    return modeAllowed && bandPostingAllowed && (mode == "FST4W" || standardMessage);
  }

  QVector<Action> finishBatchActions(QString const& mode, SpecOp specOp,
                                     bool activeStationsAvailable, QString const& accumulatedDecodes)
  {
    QVector<Action> actions;
    if (mode == "FT8" && specOp == SpecOp::FOX && activeStationsAvailable) {
      appendAction(actions, ActionKind::FlushFoxActivity, accumulatedDecodes);
    }
    return actions;
  }
}
