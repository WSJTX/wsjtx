#include "DecodedMessageReaction.hpp"

#include "Decoder/decodedtext.h"
#include "WaitFeaturePolicy.hpp"
#include "qt_helpers.hpp"

#include <QRegularExpression>
#include <QtMath>

namespace
{
  using DecodedMessageReaction::ContestHint;
  using DecodedMessageReaction::QsoReactionEffect;
  using DecodedMessageReaction::QsoReactionPlan;
  using DecodedMessageReaction::QsoReactionSnapshot;
  using DecodedMessageReaction::ReactionDisposition;
  using SpecOp = SpecialOperatingActivity;

  constexpr int euVhfType5ReportMin {52};
  constexpr int euVhfType5ReportMax {59};
  constexpr int euVhfType5SerialMin {1};
  constexpr int euVhfType5SerialMax {2047};

  QRegularExpression const& gridExpression()
  {
    static QRegularExpression const expression {"\\A(?![Rr]{2}73)[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2}){0,1}\\z"};
    return expression;
  }

  bool isSupportedModeMarker(QString const& appMode, QString const& decodeMarker)
  {
    if ("JT65" == appMode) return "#" == decodeMarker;
    if ("JT9" == appMode) return "@" == decodeMarker;
    if ("MSK144" == appMode) return "&" == decodeMarker || "^" == decodeMarker;
    if ("Q65" == appMode) return ":" == decodeMarker.left(1);
    return true;
  }

  bool canContinueAfterTxFrequencyPick(QString const& mode)
  {
    return "JT4" == mode || "JT65" == mode || mode.startsWith("JT9")
      || "Q65" == mode || "FT8" == mode || "FT4" == mode || "FST4" == mode;
  }

  bool isEuVhfType5Exchange(int exchange)
  {
    auto const report = exchange / 10000;
    auto const serial = exchange % 10000;
    return report >= euVhfType5ReportMin
      && report <= euVhfType5ReportMax
      && serial >= euVhfType5SerialMin
      && serial <= euVhfType5SerialMax;
  }

  void appendEffect(QsoReactionPlan& plan, QsoReactionEffect::Kind kind)
  {
    QsoReactionEffect effect;
    effect.kind = kind;
    plan.effects.append(effect);
  }

  void appendIntEffect(QsoReactionPlan& plan, QsoReactionEffect::Kind kind, int value)
  {
    QsoReactionEffect effect;
    effect.kind = kind;
    effect.intValue = value;
    plan.effects.append(effect);
  }

  void appendBoolEffect(QsoReactionPlan& plan, QsoReactionEffect::Kind kind, bool value)
  {
    QsoReactionEffect effect;
    effect.kind = kind;
    effect.boolValue = value;
    plan.effects.append(effect);
  }

  void appendTextEffect(QsoReactionPlan& plan, QsoReactionEffect::Kind kind, QString const& text)
  {
    QsoReactionEffect effect;
    effect.kind = kind;
    effect.text = text;
    plan.effects.append(effect);
  }

  void appendProgressEffect(QsoReactionPlan& plan, QsoProgress progress)
  {
    QsoReactionEffect effect;
    effect.kind = QsoReactionEffect::Kind::SetQsoProgress;
    effect.progress = progress;
    plan.effects.append(effect);
  }

  void appendContestHint(QsoReactionPlan& plan, ContestHint hint)
  {
    QsoReactionEffect effect;
    effect.kind = QsoReactionEffect::Kind::QueueContestHint;
    effect.contestHint = hint;
    plan.effects.append(effect);
  }

  void setProgress(QsoReactionPlan& plan, QsoProgress& progress, QsoProgress value)
  {
    appendProgressEffect(plan, value);
    progress = value;
  }

  void setTxMessageAndProgress(QsoReactionPlan& plan, QsoProgress& progress,
                               int message, QsoProgress value)
  {
    appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessage, message);
    setProgress(plan, progress, value);
  }

  void selectMessageWithProgressBetween(QsoReactionPlan& plan, QsoProgress& progress,
                                        int message, QsoProgress value)
  {
    appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessageIndex, message);
    setProgress(plan, progress, value);
    appendIntEffect(plan, QsoReactionEffect::Kind::CheckTxMessage, message);
  }

  void selectMessage(QsoReactionPlan& plan, int message)
  {
    appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessageIndex, message);
    appendIntEffect(plan, QsoReactionEffect::Kind::CheckTxMessage, message);
  }

  bool sameStation(QString const& receivedCall, QString const& selectedCall)
  {
    QString const receivedBaseCall = Radio::base_callsign(receivedCall);
    return !receivedBaseCall.isEmpty()
      && receivedBaseCall != "..." && receivedBaseCall != "<...>"
      && receivedBaseCall == Radio::base_callsign(selectedCall);
  }

  // The call without /P, /R and similar, but keeping a call area such as /4.
  QString stationCall(QString call)
  {
    call = call.toUpper();
    for (auto slash = call.lastIndexOf('/'); slash >= 0; slash = call.lastIndexOf('/')) {
      auto const suffix = call.mid(slash + 1);
      if (!Radio::is_operating_suffix(suffix) || suffix.at(0).isDigit()) break;
      call.truncate(slash);
    }
    return call;
  }

  // These match MainWindow::is77BitMode(). The other modes, and a Fox, mix base and full
  // calls for one station.
  bool comparesFullCalls(QString const& mode, SpecOp specOp)
  {
    return specOp != SpecOp::HOUND
      && (mode == "FT8" || mode == "FT4" || mode == "MSK144" || mode == "Q65" || mode == "FST4");
  }

  bool isPartner(QString const& call, DecodedText const& message, QsoReactionSnapshot const& snapshot)
  {
    return DecodedMessageReaction::isSelectedStation(call, snapshot.dxCall, snapshot.mode, snapshot.specOp,
                                                     !message.fields().acknowledgedRecipient.isEmpty());
  }

  bool isOurCall(QString const& call, QsoReactionSnapshot const& snapshot)
  {
    return DecodedMessageReaction::isSelectedStation(call, snapshot.myCall, snapshot.mode, snapshot.specOp);
  }

  // A CQ carries the full call, so here a base call does not stand for a prefix or suffix.
  bool isCqFrom(QString const& caller, QString const& selectedCall, QsoReactionSnapshot const& snapshot)
  {
    return DecodedMessageReaction::stationIdentity(caller, snapshot.mode, snapshot.specOp)
      == DecodedMessageReaction::stationIdentity(selectedCall, snapshot.mode, snapshot.specOp);
  }

  bool isResolvedCall(DecodedCallState state)
  {
    return state == DecodedCallState::Literal || state == DecodedCallState::ResolvedHash;
  }

  bool isSignedReport(QString const& text)
  {
    static QRegularExpression const expression {"\\A[+-][0-9]{2}\\z"};
    if (!expression.match(text).hasMatch()) return false;
    auto const report = text.toInt();
    return report >= -50 && report <= 49;
  }

  bool messageContainsCall(QStringList const& messageWords, QString const& call)
  {
    if (call.isEmpty()) return false;
    return messageWords.contains(call) || messageWords.contains(Radio::base_callsign(call));
  }

  struct FinalReply
  {
    QString marker;
    QStringList payload;
    bool valid {false};

    bool contains73 () const {return payload.contains ("73");}

    bool isDirectedTo (QsoReactionSnapshot const& snapshot, QString const& partner = {}) const
    {
      if (!valid || payload.size () != 3 || payload.at (2) != "73"
          || !isSupportedModeMarker (snapshot.mode, marker)) return false;
      return isOurCall (payload.at (0), snapshot)
        && DecodedMessageReaction::isSelectedStation (
          payload.at (1), partner.isEmpty () ? snapshot.hisCall : partner, snapshot.mode, snapshot.specOp);
    }
  };

  FinalReply parseFinalReply (DecodedText const& message)
  {
    return {message.modeMarker(), message.payloadWords(),
            message.hasValidHeader() && !message.fields().hasMalformedCalls};
  }

  bool appendFinalReplyPlan(DecodedText const& message, FinalReply const& reply, QsoReactionSnapshot const& snapshot,
                            QsoReactionPlan& plan, bool allowPartnerSelection = false)
  {
    bool const timedOut = snapshot.completion.phase == QsoCompletionPhase::TimedOut;
    if ((snapshot.completion.phase != QsoCompletionPhase::AwaitingFinal73
         && snapshot.completion.phase != QsoCompletionPhase::FinalReplyPending && !timedOut)
        || (!snapshot.autoEnabled && !timedOut) || snapshot.tuning
        || !snapshot.repeatTx || !snapshot.sendRr73
        || (snapshot.mode != "MSK144" && snapshot.mode != "Q65") || message.isTX()) {
      return false;
    }

    if (!reply.contains73 ()) return false;
    bool const directed = reply.isDirectedTo (snapshot);
    if (!directed && allowPartnerSelection) return false;
    plan.reason = "73 does not match RR73 repeat QSO";
    if (!directed) return true;

    plan.disposition = ReactionDisposition::Reacted;
    plan.reason = "final reply completes RR73 repeat";
    if (snapshot.completion.phase == QsoCompletionPhase::FinalReplyPending) return true;
    appendEffect(plan, QsoReactionEffect::Kind::RecordFinalConfirmation);
    if (snapshot.loggingEnabled && !snapshot.completion.logRequested) {
      appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
    }
    if (snapshot.mode == "MSK144" && !timedOut) {
      appendIntEffect(plan, QsoReactionEffect::Kind::ScheduleRepeatFinish,
                      int(750.0 * snapshot.trPeriod));
    } else {
      appendEffect(plan, QsoReactionEffect::Kind::FinishRepeat);
    }
    return true;
  }

  bool isExplicitStationSelection(DecodedMessageReaction::SelectionOrigin origin)
  {
    using Origin = DecodedMessageReaction::SelectionOrigin;
    return origin == Origin::ManualLeftPane || origin == Origin::ManualRightPane
      || origin == Origin::Udp;
  }

  bool hasUnresolvedQsoCall(DecodedText const& message)
  {
    auto const& fields = message.fields();
    return message.isStandardMessage()
      && (fields.destinationState == DecodedCallState::UnresolvedHash
          || fields.senderState == DecodedCallState::UnresolvedHash);
  }

  bool isSignoffForCurrentQso(DecodedText const& message, QsoReactionSnapshot const& snapshot)
  {
    QStringList const messageWords = message.payloadWords();
    if (!messageWords.filter(QRegularExpression {"^(73|RR73)$"}).size()) return false;

    return messageContainsCall(messageWords, snapshot.baseCall)
      && (messageContainsCall(messageWords, snapshot.dxCall)
          || messageContainsCall(messageWords, snapshot.hisCall));
  }

  // The first field can also be a word such as DE, which addresses nobody in particular.
  bool isAddressedToAnotherStation(DecodedText const& message, QsoReactionSnapshot const& snapshot)
  {
    auto const& fields = message.fields();
    return message.isStandardMessage() && isResolvedCall(fields.destinationState)
      && Radio::is_callsign(fields.destination)
      && !isOurCall(fields.destination, snapshot);
  }

  bool isAcceptableFreeText73(DecodedText const& message, QStringList const& messageWords,
                              QsoReactionSnapshot const& snapshot)
  {
    bool const is73 = messageWords.filter(QRegularExpression {"^(73|RR73)$"}).size();
    if (!is73 || snapshot.qsoProgress < QsoProgress::RogerReport) return false;
    if (isAddressedToAnotherStation(message, snapshot)) return false;
    if (!message.isStandardMessage()) return snapshot.mode != "MSK144";

    return messageWords.contains(snapshot.baseCall)
      || messageWords.contains(snapshot.myCall)
      || messageContainsCall(messageWords, snapshot.dxCall)
      || messageWords.contains("DE");
  }

  bool appendCallFrequencyAndPeriod(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                                    QsoReactionPlan& plan, bool changesOnly)
  {
    auto const parts = message.payloadWords();
    if (parts.size() >= 2 && snapshot.fastMode && parts[0] == "CQ" && snapshot.transceiverOnline) {
      bool ok = false;
      auto const kHz = parts[1].toUInt(&ok);
      auto const dialFrequency = snapshot.nominalFrequency / 1000000 * 1000000 + 1000 * kHz;
      if (ok && kHz >= 10 && parts[1].size() == 3 && (!changesOnly || dialFrequency != snapshot.nominalFrequency)) {
        if (snapshot.nominalQsyAllowed) {
          QsoReactionEffect effect;
          effect.kind = QsoReactionEffect::Kind::ApplyFastCqQsy;
          effect.frequency = dialFrequency;
          effect.text = QString {"QSY %1"}.arg(snapshot.nominalFrequency / 1e6, 7, 'f', 3);
          effect.boolValue = snapshot.mode == "MSK144";
          effect.userInitiated = snapshot.selectionOrigin == DecodedMessageReaction::SelectionOrigin::ManualLeftPane
            || snapshot.selectionOrigin == DecodedMessageReaction::SelectionOrigin::ManualRightPane;
          plan.effects.append(effect);
        } else if (changesOnly) {
          return false;
        } else if (snapshot.selectionOrigin != DecodedMessageReaction::SelectionOrigin::None) {
          appendEffect(plan, QsoReactionEffect::Kind::RejectNominalQsy);
          return false;
        }
      }
    }

    int const nmod = fmod(double(message.timeInSeconds()), 2.0 * snapshot.trPeriod);
    bool txFirst = nmod != 0;
    if (snapshot.specOp == SpecOp::HOUND) txFirst = false;
    if (snapshot.specOp == SpecOp::FOX) txFirst = true;
    if (!changesOnly || txFirst != snapshot.txFirst)
      appendBoolEffect(plan, QsoReactionEffect::Kind::SetTxFirst, txFirst);
    return true;
  }

  struct EntryAnalysis
  {
    bool continueProcessing {false};
    QString reason;
    QStringList messageWords;
    QStringList payloadWords;
    QString firstCall;
    QString hisCall;
    QString hisGrid;
    QString qsoPartnerBaseCall;
    QString hisBaseCall;
    bool is73 {false};
  };

  EntryAnalysis analyzeEntry(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                             QsoReactionPlan& plan)
  {
    EntryAnalysis analysis;
    if (snapshot.selectionOrigin == DecodedMessageReaction::SelectionOrigin::Udp
        && snapshot.transmittingSignoff && isSignoffForCurrentQso(message, snapshot)) {
      analysis.reason = "udp reply ignored while transmitting 73";
      return analysis;
    }

    if (!message.hasValidHeader()) {
      analysis.reason = "decode has too few fields";
      return analysis;
    }

    if (!isSupportedModeMarker(snapshot.mode, message.modeMarker())) {
      analysis.reason = "decode mode marker does not match current mode";
      return analysis;
    }
    auto const& fields = message.fields();
    if (fields.hasMalformedCalls) {
      analysis.reason = "message has malformed callsign fields";
      return analysis;
    }

    int const frequency = message.frequencyOffset();
    if (message.isTX()) {
      if (!snapshot.enableVhfFeatures) {
        if (!snapshot.modifiers.shift) {
          appendIntEffect(plan, QsoReactionEffect::Kind::SetRxFrequency, frequency);
        }
        if ((snapshot.modifiers.ctrl || snapshot.modifiers.shift) && !snapshot.holdTxFrequency) {
          appendIntEffect(plan, QsoReactionEffect::Kind::SetTxFrequency, frequency);
        }
      }
      analysis.reason = "transmitted decode only adjusts frequencies";
      return analysis;
    }

    if (!appendCallFrequencyAndPeriod(message, snapshot, plan, false)) {
      analysis.reason = "fast CQ requires a blocked nominal QSY";
      return analysis;
    }

    analysis.messageWords = message.messageWords();
    if (analysis.messageWords.size() < 3) {
      analysis.reason = "message has too few message words";
      return analysis;
    }

    message.deCallAndGrid(analysis.hisCall, analysis.hisGrid);
    if (message.isStandardMessage() && analysis.hisCall == "...") {
      analysis.reason = "structured message has unresolved sender";
      return analysis;
    }
    if (snapshot.doubleClicked && analysis.hisCall == snapshot.baseCall) {
      analysis.reason = "double-click would start QSO with own base call";
      return analysis;
    }

    if (snapshot.doubleClicked
        && DecodedMessageReaction::isFinal73ForOperator(message, snapshot.baseCall)
        && sameStation(fields.sender, analysis.hisCall)) {
      analysis.reason = "double-click on final 73 from current QSO";
      return analysis;
    }

    analysis.payloadWords = message.payloadWords();
    if (analysis.payloadWords.size() >= 4) {
      if (analysis.messageWords.size() < 4) {
        analysis.reason = "payload has contest shape but message words are incomplete";
        return analysis;
      }
      int const serial = analysis.payloadWords.at(analysis.payloadWords.size() - 2).toInt();
      if (isEuVhfType5Exchange(serial)) {
        analysis.hisCall = analysis.payloadWords.at(1);
        analysis.hisGrid = analysis.payloadWords.at(analysis.payloadWords.size() - 1);
      }
    }

    analysis.is73 = analysis.messageWords.filter(QRegularExpression {"^(73|RR73)$"}).size();
    bool const hasHashedCall = fields.destinationState == DecodedCallState::ResolvedHash
      || fields.senderState == DecodedCallState::ResolvedHash
      || fields.acknowledgedRecipientState == DecodedCallState::ResolvedHash
      || fields.destinationState == DecodedCallState::UnresolvedHash
      || fields.senderState == DecodedCallState::UnresolvedHash;
    if (!analysis.is73 && !message.isStandardMessage() && !hasHashedCall) {
      analysis.reason = "non-standard free text is not processable";
      return analysis;
    }
    bool const rogerReport = fields.exchange.startsWith("R+") || fields.exchange.startsWith("R-");
    bool const signedReport = fields.exchange.startsWith('+') || fields.exchange.startsWith('-');
    if ((rogerReport && !isSignedReport(fields.exchange.mid(1)))
        || (signedReport && !isSignedReport(fields.exchange))) {
      analysis.reason = "message has an invalid signal report";
      return analysis;
    }

    if ((message.isJT9() && snapshot.mode != "JT9" && snapshot.mode != "JT4")
        || (message.isJT65() && snapshot.mode != "JT65" && snapshot.mode != "JT4")) {
      analysis.reason = "JT9/JT65 decode not allowed in current mode";
      return analysis;
    }

    if (snapshot.specOp == SpecOp::HOUND
        && DecodedMessageReaction::isOtherHoundReport(analysis.messageWords)) {
      analysis.reason = "hound ignores other hounds";
      return analysis;
    }

    analysis.firstCall = message.call();
    if (message.isStandardMessage() && analysis.firstCall == "..."
        && !isExplicitStationSelection(snapshot.selectionOrigin)
        && !sameStation(analysis.messageWords.value(1), snapshot.baseCall)) {
      analysis.reason = "structured message has unresolved recipient";
      return analysis;
    }
    if (analysis.firstCall.length() >= 4 && analysis.firstCall.mid(0, 3) == "CQ ") {
      analysis.firstCall = "CQ";
    } else if (analysis.firstCall.startsWith("QRZ ")) {
      analysis.firstCall = "QRZ";
    }
    if (!snapshot.fastMode
        && (!snapshot.enableVhfFeatures || snapshot.mode == "FT8"
            || snapshot.mode == "FT4" || snapshot.mode == "FST4")) {
      bool const callOrCq = (Radio::is_callsign(analysis.firstCall)
                             && analysis.firstCall != snapshot.myCall
                             && analysis.firstCall != snapshot.baseCall
                             && analysis.firstCall != "DE")
        || analysis.firstCall == "CQ" || analysis.firstCall == "QRZ"
        || snapshot.modifiers.ctrl || snapshot.modifiers.shift;
      if (callOrCq) {
        if (((snapshot.specOp != SpecOp::HOUND) || snapshot.mode != "FT8")
            && (!snapshot.holdTxFrequency || snapshot.modifiers.shift || snapshot.modifiers.ctrl)) {
          appendIntEffect(plan, QsoReactionEffect::Kind::SetTxFrequency, frequency);
        }
        if (!canContinueAfterTxFrequencyPick(snapshot.mode)) {
          analysis.reason = "frequency-pick-only mode";
          return analysis;
        }
      }
    }

    analysis.qsoPartnerBaseCall = Radio::base_callsign(snapshot.dxCall);
    analysis.hisBaseCall = Radio::base_callsign(analysis.hisCall);
    analysis.continueProcessing = true;
    return analysis;
  }

  void appendReactedTail(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                         EntryAnalysis const& analysis, QsoProgress progress,
                         QsoReactionPlan& plan)
  {
    bool const freeText73 = analysis.is73 && !message.isStandardMessage();
    bool const anotherStation = analysis.hisBaseCall != analysis.qsoPartnerBaseCall
      || (sameStation(analysis.hisCall, snapshot.dxCall)
          && (!isPartner(analysis.hisCall, message, snapshot)
              || (analysis.firstCall == "CQ" && !isCqFrom(analysis.hisCall, snapshot.dxCall, snapshot))));
    // During a QSO a match on the base call alone, such as W1AW/P, keeps the selected W1AW/4GA.
    bool const keepSelectedCall = !anotherStation && !snapshot.callingCq
      && snapshot.qsoProgress > QsoProgress::Calling
      && !isExplicitStationSelection(snapshot.selectionOrigin)
      && DecodedMessageReaction::stationIdentity(analysis.hisCall, snapshot.mode, snapshot.specOp) == analysis.hisBaseCall
      && !isCqFrom(analysis.hisCall, snapshot.dxCall, snapshot);
    if (snapshot.autoReply) {
      appendBoolEffect(plan, QsoReactionEffect::Kind::SetCallingCq, progress == QsoProgress::Calling);
    }
    appendIntEffect(plan, QsoReactionEffect::Kind::SetMaxPoints, -1);
    if (snapshot.rxFrequencyEnabled && snapshot.mode != "MSK144" && !snapshot.modifiers.shift) {
      appendIntEffect(plan, QsoReactionEffect::Kind::SetRxFrequency, message.frequencyOffset());
    }

    if (snapshot.selectionOrigin != DecodedMessageReaction::SelectionOrigin::ManualRightPane) {
      appendEffect(plan, QsoReactionEffect::Kind::RefreshQsoPaneIfChanged);
    }

    if (!freeText73 && Radio::is_callsign(analysis.hisCall)
        && (anotherStation || analysis.hisBaseCall != analysis.hisCall)) {
      if (analysis.qsoPartnerBaseCall != analysis.hisBaseCall) {
        appendEffect(plan, QsoReactionEffect::Kind::ClearDxGrid);
      }
      bool const suppressCallChange = sameStation(message.fields().destination, snapshot.myCall)
        && message.fields().exchange == "73"
        && snapshot.respondPolicy == AutoRespondPolicy::MaxSignal;
      if (!suppressCallChange && !keepSelectedCall) {
        appendTextEffect(plan, QsoReactionEffect::Kind::SetDxCall, analysis.hisCall);
      }
    }
    if (!freeText73 && analysis.hisGrid.contains(gridExpression())) {
      appendTextEffect(plan, QsoReactionEffect::Kind::SetDxGrid, analysis.hisGrid);
    } else if (!freeText73) {
      appendEffect(plan, QsoReactionEffect::Kind::LookupDecodedGrid);
    }
    appendEffect(plan, QsoReactionEffect::Kind::Lookup);
    appendEffect(plan, QsoReactionEffect::Kind::CaptureHisGrid);

    if (snapshot.doubleClicked) {
      appendEffect(plan, QsoReactionEffect::Kind::ExtractReceivedReport);
    }

    if (!snapshot.sentReport || anotherStation
        || snapshot.mode == "FT8" || snapshot.mode == "FT4" || snapshot.mode == "FST4") {
      int report = message.report().toInt();
      if (snapshot.mode == "MSK144" && snapshot.shortMessages) {
        if (report <= -2) report = -3;
        if (report >= -1 && report <= 1) report = 0;
        if (report >= 2 && report <= 4) report = 3;
        if (report >= 5 && report <= 7) report = 6;
        if (report >= 8 && report <= 11) report = 10;
        if (report >= 12 && report <= 14) report = 13;
        if (report >= 15) report = 16;
      }
      appendIntEffect(plan, QsoReactionEffect::Kind::SetReport, report);
    }

    appendBoolEffect(plan, QsoReactionEffect::Kind::SetTuMessage, false);
    if (!snapshot.tx73Count) {
      appendEffect(plan, QsoReactionEffect::Kind::GenerateStandardMessages);
    }
    if (snapshot.transmitting) {
      appendBoolEffect(plan, QsoReactionEffect::Kind::SetRestart, true);
    }
    if (snapshot.autoSequenceEnabled && !snapshot.doubleClicked && snapshot.mode != "FT4") return;
    if (snapshot.quickCall && snapshot.doubleClicked) {
      QsoReactionEffect effect;
      effect.kind = QsoReactionEffect::Kind::SetAutoEnabled;
      effect.boolValue = true;
      effect.userInitiated = snapshot.selectionOrigin == DecodedMessageReaction::SelectionOrigin::ManualLeftPane
        || snapshot.selectionOrigin == DecodedMessageReaction::SelectionOrigin::ManualRightPane;
      plan.effects.append(effect);
    }
    appendBoolEffect(plan, QsoReactionEffect::Kind::SetDoubleClicked, false);
  }
}

namespace DecodedMessageReaction
{
  bool isSelectedStation(QString const& receivedCall, QString const& selectedCall,
                         QString const& mode, SpecialOperatingActivity specOp, bool dualMessage)
  {
    if (!sameStation(receivedCall, selectedCall)) return false;
    if (!comparesFullCalls(mode, specOp)) return true;
    auto const baseCall = Radio::base_callsign(receivedCall);
    auto const received = stationCall(receivedCall);
    auto const selected = stationCall(selectedCall);
    // A Fox signs its base call in single messages and its full call in dual ones.
    return received == selected || received == baseCall || (dualMessage && selected == baseCall);
  }

  QString stationIdentity(QString const& call, QString const& mode, SpecialOperatingActivity specOp)
  {
    return comparesFullCalls(mode, specOp) ? stationCall(call) : Radio::base_callsign(call);
  }

  bool isFinal73ForOperator(DecodedText const& message, QString const& myCall)
  {
    auto const& fields = message.fields();
    return fields.exchange == "73" && sameStation(fields.destination, myCall);
  }

  bool isOtherHoundReport(QStringList const& messageWords)
  {
    static QRegularExpression const report {R"(R[-+][0-9]+)"};
    return messageWords.indexOf(report) >= 1;
  }

  bool shouldDeferAutoTxStopAfterRrr(QString const& mode, bool repeatTx, bool sendRr73)
  {
    return !sendRr73 && (mode == "MSK144" || (mode == "Q65" && repeatTx));
  }

  void applyAutoTxStopAfterLogging(QString const& mode, bool repeatTx, bool sendRr73,
                                   std::function<void()> stopAutoTx)
  {
    if (!shouldDeferAutoTxStopAfterRrr(mode, repeatTx, sendRr73)) {
      stopAutoTx();
    }
  }

  QsoReactionPlan planProcessMessage(DecodedText const& message, QsoReactionSnapshot const& snapshot)
  {
    QsoReactionPlan plan;
    if (appendFinalReplyPlan(message, parseFinalReply (message), snapshot, plan,
                            isExplicitStationSelection(snapshot.selectionOrigin))) return plan;
    EntryAnalysis const analysis = analyzeEntry(message, snapshot, plan);
    if (!analysis.continueProcessing) {
      plan.reason = analysis.reason;
      return plan;
    }

    auto progress = snapshot.qsoProgress;
    bool reacted = false;
    auto const& fields = message.fields();
    bool const acknowledgesUs = isResolvedCall(fields.acknowledgedRecipientState)
      && isOurCall(fields.acknowledgedRecipient, snapshot);
    bool const deSignoff = analysis.firstCall == "DE"
      && analysis.messageWords.size() > 4 && analysis.messageWords.at(4) == "73";
    bool const partnerDeSignoff = deSignoff && progress == QsoProgress::Rogers
      && isPartner(analysis.hisCall, message, snapshot);
    bool const addressed = isOurCall(fields.destination, snapshot) || acknowledgesUs
      || (analysis.firstCall == "DE"
          && (!deSignoff || partnerDeSignoff
              || !isExplicitStationSelection(snapshot.selectionOrigin)));

    if (analysis.is73 && !message.isStandardMessage()) {
      selectMessage(plan, 5);
      setProgress(plan, progress, QsoProgress::Signoff);
      reacted = true;
    } else if (addressed) {
      QString word2;
      int const payloadSize = analysis.payloadWords.size();
      if (payloadSize >= 3) word2 = analysis.payloadWords.at(2);
      int reportOrSerial = word2.toInt();
      QString finalPayloadWord;
      if (payloadSize >= 4) {
        reportOrSerial = analysis.payloadWords.at(payloadSize - 2).toInt();
        finalPayloadWord = analysis.payloadWords.at(payloadSize - 1);
      }
      bool const rttyReport = reportOrSerial >= 529 && reportOrSerial <= 599;
      bool const euVhfExchange = isEuVhfType5Exchange(reportOrSerial);
      bool hintShown = snapshot.contestHintShown;
      if (!hintShown && euVhfExchange && snapshot.specOp != SpecOp::EU_VHF) {
        appendContestHint(plan, ContestHint::EuVhf);
        hintShown = true;
      }

      QStringList const fullWords = message.payloadWords();
      int const fullWordCount = fullWords.size();
      if (fullWordCount < 2) {
        plan.reason = "decode has too few payload fields";
        return plan;
      }
      QString fieldDayLead = fullWords.at(fullWordCount - 2);
      QString const fieldDayClass = fieldDayLead.right(1);
      bool fieldDayMessage = fieldDayClass >= "A" && fieldDayClass <= "F"
        && fieldDayLead.size() <= 3 && fullWordCount >= 4;
      int const fieldDayNumber = fieldDayLead.remove(fieldDayClass).toInt();
      if (fieldDayNumber < 1) fieldDayMessage = false;
      if (fieldDayMessage) {
        appendTextEffect(plan, QsoReactionEffect::Kind::SetReceivedExchange,
                         fullWords.at(fullWordCount - 2) + " " + fullWords.at(fullWordCount - 1));
        fieldDayLead = fullWords.at(fullWordCount - 3);
      }
      if (!hintShown) {
        if (fieldDayMessage && snapshot.specOp != SpecOp::FIELD_DAY) {
          appendContestHint(plan, ContestHint::FieldDay);
          hintShown = true;
        } else if (rttyReport && snapshot.specOp != SpecOp::RTTY) {
          appendContestHint(plan, ContestHint::Rtty);
          hintShown = true;
        }
      }

      if ((snapshot.specOp == SpecOp::EU_VHF || snapshot.specOp == SpecOp::RTTY
           || snapshot.specOp == SpecOp::FIELD_DAY)
          && (fields.destinationState == DecodedCallState::UnresolvedHash
              || fields.senderState == DecodedCallState::UnresolvedHash)) {
        plan.reason = "contest message contains unresolved call";
        return plan;
      }
      bool const selectingPartner = snapshot.doubleClicked
        || (snapshot.selectionOrigin == SelectionOrigin::Udp && snapshot.dxCall.isEmpty());
      if (snapshot.specOp == SpecOp::EU_VHF && analysis.messageWords.size() > 3
          && isOurCall(analysis.messageWords.at(2), snapshot)
          && !isPartner(analysis.messageWords.at(3), message, snapshot)
          && !selectingPartner) {
        plan.reason = "EU VHF message is from a different QSO partner";
        return plan;
      }

      bool const automaticProgression = snapshot.selectionOrigin == SelectionOrigin::None
        || snapshot.selectionOrigin == SelectionOrigin::Synthetic;
      if (automaticProgression && !snapshot.callingCq && progress > QsoProgress::Calling
          && !euVhfExchange && !analysis.hisCall.isEmpty() && analysis.hisCall != "..."
          && !isPartner(analysis.hisCall, message, snapshot)) {
        plan.reason = "automatic message is from a different QSO partner";
        return plan;
      }

      bool const contestCapable = snapshot.mode == "FT4" || snapshot.mode == "FT8"
        || snapshot.mode == "Q65" || snapshot.mode == "MSK144";
      if (analysis.messageWords.size() > 4
          && (isOurCall(analysis.messageWords.at(2), snapshot)
              || analysis.messageWords.at(2) == "DE")
          && (isPartner(analysis.messageWords.at(3), message, snapshot)
              || selectingPartner || euVhfExchange || progress == QsoProgress::Calling)) {
        reacted = true;
        if (analysis.messageWords.at(4).contains(gridExpression()) && snapshot.specOp != SpecOp::EU_VHF) {
          if ((snapshot.specOp == SpecOp::NA_VHF || snapshot.specOp == SpecOp::WW_DIGI
               || snapshot.specOp == SpecOp::ARRL_DIGI || snapshot.specOp == SpecOp::Q65_PILEUP)
              && contestCapable) {
            setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
            if (snapshot.specOp == SpecOp::NA_VHF && snapshot.mode == "FT4" && snapshot.ncccSprint) {
              if (snapshot.autoEnabled && snapshot.loggingEnabled) {
                appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
              }
              appendIntEffect(plan, QsoReactionEffect::Kind::ScheduleNcccAutoReset,
                              int(850.0 * snapshot.trPeriod));
              if (snapshot.loggingEnabled) {
                appendBoolEffect(plan, QsoReactionEffect::Kind::SetNoLogging, true);
                appendIntEffect(plan, QsoReactionEffect::Kind::ScheduleNoLoggingReset, 20000);
              }
            }
          } else if (snapshot.mode == "JT65" && analysis.messageWords.size() > 5
                     && analysis.messageWords.at(5) == "OOO") {
            setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
          } else {
            setTxMessageAndProgress(plan, progress, 2, QsoProgress::Report);
          }
          reacted = true;
        } else if (finalPayloadWord.contains(gridExpression()) && snapshot.specOp == SpecOp::EU_VHF) {
          if (!reportOrSerial) {
            setTxMessageAndProgress(plan, progress, 2, QsoProgress::Report);
          } else if (word2 == "R") {
            setTxMessageAndProgress(plan, progress, 4, QsoProgress::Rogers);
          } else {
            setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
          }
          reacted = true;
        } else if (snapshot.specOp == SpecOp::RTTY && rttyReport) {
          if (word2 == "R") {
            setTxMessageAndProgress(plan, progress, 4, QsoProgress::Rogers);
          } else {
            setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
          }
          appendTextEffect(plan, QsoReactionEffect::Kind::SetReceivedExchange,
                           fullWords[fullWordCount - 2] + " " + fullWords[fullWordCount - 1]);
          reacted = true;
        } else if (snapshot.specOp == SpecOp::FIELD_DAY && fieldDayMessage) {
          if (fieldDayLead == "R") {
            setTxMessageAndProgress(plan, progress, 4, QsoProgress::Rogers);
          } else {
            setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
          }
          reacted = true;
        } else {
          QString const word3 = analysis.messageWords.at(4);
          bool word3NumberValid = false;
          int const word3Number = word3.toInt(&word3NumberValid);
          bool const signoffLike = word3 == "RRR"
            || (word3 == "73" && progress == QsoProgress::Rogers)
            || word3 == "RR73" || (word3 == "R" && progress != QsoProgress::Report);
          if (signoffLike) {
            if (snapshot.mode == "FT4" && word3 == "RR73") {
              appendEffect(plan, QsoReactionEffect::Kind::RecordRr73Received);
            }
            appendBoolEffect(plan, QsoReactionEffect::Kind::SetTuMessage, false);
            appendTextEffect(plan, QsoReactionEffect::Kind::SetNextCall, QString {});
            static QRegularExpression const leadingRReport {"^R(?!R73|RR)"};
            static QRegularExpression const rogerAck {"^RR(?:R|73)$"};
            if (word3.contains(leadingRReport) && progress != QsoProgress::RogerReport) {
              selectMessage(plan, 4);
            } else if ((progress > QsoProgress::Calling && progress < QsoProgress::Rogers)
                       || word3.contains(rogerAck)) {
              selectMessage(plan, 5);
            } else if (progress == QsoProgress::Rogers) {
              if (snapshot.loggingEnabled) {
                if (!(snapshot.mode == "FT4" && snapshot.specOp == SpecOp::NA_VHF
                      && snapshot.ncccSprint)) {
                  appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
                }
              } else {
                appendEffect(plan, QsoReactionEffect::Kind::CeaseAutoTx);
              }
              if (shouldDeferAutoTxStopAfterRrr(snapshot.mode, snapshot.repeatTx, snapshot.sendRr73)) {
                appendIntEffect(plan, QsoReactionEffect::Kind::ClickTxMessage, 5);
                appendIntEffect(plan, QsoReactionEffect::Kind::ScheduleAutoFlagOff,
                                int(1000.0 * snapshot.trPeriod));
              } else {
                selectMessage(plan, 6);
              }
            } else if (snapshot.tx1Enabled) {
              selectMessageWithProgressBetween(plan, progress, 1, QsoProgress::Replying);
            } else {
              selectMessageWithProgressBetween(plan, progress, 2, QsoProgress::Report);
            }
            if (progress >= QsoProgress::RogerReport) {
              setProgress(plan, progress, QsoProgress::Signoff);
            }
            reacted = true;
          } else if ((progress >= QsoProgress::Report
                      || (progress >= QsoProgress::Replying
                          && (snapshot.mode == "MSK144" || snapshot.mode == "FT8"
                              || snapshot.mode == "FT4" || snapshot.mode == "Q65")))
                     && (word3 == "R" || (word3.startsWith('R') && isSignedReport(word3.mid(1))))) {
            appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessageIndex, 4);
            setProgress(plan, progress, QsoProgress::Rogers);
            if (snapshot.specOp == SpecOp::RTTY) {
              int const rttyExchange = fullWords[fullWordCount - 2].toInt();
              if (rttyExchange >= 529 && rttyExchange <= 599) {
                appendTextEffect(plan, QsoReactionEffect::Kind::SetReceivedExchange,
                                 fullWords[fullWordCount - 2] + " " + fullWords[fullWordCount - 1]);
              }
            }
            appendIntEffect(plan, QsoReactionEffect::Kind::CheckTxMessage, 4);
            reacted = true;
          } else if (progress >= QsoProgress::Calling
                     && (isSignedReport(word3)
                         || (word3.startsWith('R') && isSignedReport(word3.mid(1)))
                         || (word3NumberValid && word3Number >= 529 && word3Number <= 599))) {
            if (snapshot.specOp == SpecOp::EU_VHF || snapshot.specOp == SpecOp::FIELD_DAY
                || snapshot.specOp == SpecOp::RTTY) {
              setTxMessageAndProgress(plan, progress, 2, QsoProgress::Report);
            } else if (word3.startsWith("R-") || word3.startsWith("R+")) {
              setTxMessageAndProgress(plan, progress, 4, QsoProgress::Rogers);
            } else {
              setTxMessageAndProgress(plan, progress, 3, QsoProgress::RogerReport);
            }
            reacted = true;
          }
        }
      } else if (acknowledgesUs && fields.exchangeWords.size() == 1 && isSignedReport(fields.exchange)) {
        if (snapshot.loggingEnabled) appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
        else appendEffect(plan, QsoReactionEffect::Kind::CeaseAutoTx);
        selectMessage(plan, 6);
        reacted = true;
      } else if (progress >= QsoProgress::Rogers && analysis.messageWords.size() > 3
                 && isOurCall(analysis.messageWords.at(2), snapshot)
                 && analysis.messageWords.at(3) == "73") {
        selectMessage(plan, 5);
        setProgress(plan, progress, QsoProgress::Signoff);
        reacted = true;
      } else if (!(snapshot.autoReply && progress > QsoProgress::Calling)) {
        if (analysis.messageWords.size() > 5
            && isOurCall(analysis.messageWords.at(2), snapshot)
            && analysis.messageWords.at(5) == "OOO") {
          selectMessageWithProgressBetween(plan, progress, 3, QsoProgress::RogerReport);
          reacted = true;
        } else if (!analysis.is73) {
          selectMessageWithProgressBetween(plan, progress, 2, QsoProgress::Report);
          if (snapshot.doubleClickAfterCqFrequency && snapshot.transmitting) {
            appendEffect(plan, QsoReactionEffect::Kind::StopTx);
            appendIntEffect(plan, QsoReactionEffect::Kind::StartTxAgainTimer, 1500);
          }
          appendBoolEffect(plan, QsoReactionEffect::Kind::SetDoubleClickAfterCqFrequency, false);
          reacted = true;
        }
      }
    } else if (isExplicitStationSelection(snapshot.selectionOrigin)
               || !(snapshot.autoEnabled && snapshot.selectedTxMessage == 3
                 && analysis.is73)) {
      if (snapshot.tx1Enabled) {
        selectMessageWithProgressBetween(plan, progress, 1, QsoProgress::Replying);
      } else {
        selectMessageWithProgressBetween(plan, progress, 2, QsoProgress::Report);
      }
      reacted = true;
    } else {
      reacted = true;
    }

    if (!reacted) {
      plan.reason = "message does not require a response";
      return plan;
    }
    plan.disposition = ReactionDisposition::Reacted;
    plan.reason = "message advances QSO reaction";
    appendReactedTail(message, snapshot, analysis, progress, plan);
    if (isExplicitStationSelection(snapshot.selectionOrigin)) {
      QsoReactionEffect effect;
      effect.kind = QsoReactionEffect::Kind::DisarmAutoRespondSelection;
      plan.effects.prepend(effect);
    }
    return plan;
  }

  QsoReactionPlan planAutoSequence(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                                   AutoSequencePhase phase, unsigned startTolerance,
                                   unsigned stopTolerance)
  {
    QsoReactionPlan plan;
    if (!message.hasValidHeader() || message.fields().hasMalformedCalls) {
      plan.reason = "invalid decoded message";
      return plan;
    }
    if (phase == AutoSequencePhase::LegacyShortMessage) {
      if (static_cast<unsigned>(qAbs(message.frequencyOffset() - snapshot.rxFrequency)) > startTolerance) {
        plan.reason = "short message is out of tolerance";
        return plan;
      }
      auto const words = message.payloadWords();
      if (isOurCall(message.fields().destination, snapshot) && words.contains("OOO")) {
        appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessage, 3);
      }
      if (words == QStringList {"RO"}) appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessage, 4);
      if (words == QStringList {"RRR"} || words == QStringList {"73"})
        appendIntEffect(plan, QsoReactionEffect::Kind::SetTxMessage, 5);
      if (!plan.effects.isEmpty()) {
        plan.disposition = ReactionDisposition::Reacted;
        plan.reason = "short message advances auto sequence";
      } else {
        plan.reason = "short message does not advance auto sequence";
      }
      return plan;
    }

    auto const finalReply = parseFinalReply (message);
    if ((snapshot.completion.phase == QsoCompletionPhase::Cancelled
         || (snapshot.completion.phase == QsoCompletionPhase::Finished && snapshot.completion.confirmed))
        && finalReply.isDirectedTo (snapshot, snapshot.completion.call)) {
      plan.reason = "repeat contact no longer accepts automatic final replies";
      return plan;
    }
    if (appendFinalReplyPlan(message, finalReply, snapshot, plan)) return plan;

    if (snapshot.mode == "Q65" && snapshot.repeatTx && !snapshot.sendRr73
        && snapshot.autoEnabled
        && snapshot.qsoProgress == QsoProgress::Rogers && snapshot.selectedTxMessage == 4
        && !message.isTX()
        && finalReply.isDirectedTo (snapshot)) {
      if (snapshot.tuning) {
        plan.reason = "tuning does not complete a Q65 repeat";
        return plan;
      }
      appendEffect(plan, QsoReactionEffect::Kind::RecordFinalConfirmation);
      if (snapshot.loggingEnabled && !snapshot.completion.logRequested)
        appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
      appendEffect(plan, QsoReactionEffect::Kind::FinishRepeat);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "final Q65 repeat reply ends the QSO";
      return plan;
    }

    QStringList const messageWords = message.messageWords();
    bool const is73 = messageWords.filter(QRegularExpression {"^(73|RR73)$"}).size();
    auto const& fields = message.fields();
    bool const mskRReport = snapshot.mode == "MSK144"
      && isPartner(fields.sender, message, snapshot) && fields.exchange == "R";
    if (messageWords.size() <= 3 || !(message.isStandardMessage() || is73 || mskRReport)) {
      plan.reason = "message is not an auto-sequence candidate";
      return plan;
    }
    int const frequency = message.frequencyOffset();
    bool const withinTolerance = static_cast<unsigned>(qAbs(snapshot.rxFrequency - frequency)) <= startTolerance
      || static_cast<unsigned>(qAbs(snapshot.txFrequency - frequency)) <= startTolerance;
    QStringList const words = message.payloadWords();
    QString thirdPayloadWord;
    int reportOrSerial = 0;
    if (words.size() > 2) {
      thirdPayloadWord = words.at(2);
      if (words.size() > 3) {
        reportOrSerial = thirdPayloadWord.toInt();
        if (thirdPayloadWord == "R") reportOrSerial = words.at(3).toInt();
      }
    }
    bool const euVhfSerial = isEuVhfType5Exchange(reportOrSerial);
    auto const exchangeWords = fields.exchangeWords;
    bool const completeEuVhfExchange = exchangeWords.size() == 2
      || (exchangeWords.size() == 3 && exchangeWords.first() == "R");
    if (euVhfSerial && completeEuVhfExchange
        && gridExpression().match(exchangeWords.last()).hasMatch()
        && fields.destinationState == DecodedCallState::ResolvedHash
        && isOurCall(fields.destination, snapshot)) {
      appendTextEffect(plan, QsoReactionEffect::Kind::SetReceivedExchange,
                       exchangeWords.mid(exchangeWords.first() == "R" ? 1 : 0).join(' '));
    }

    if (snapshot.autoEnabled
        && (snapshot.qsoProgress == QsoProgress::Replying
            || (!snapshot.tx1Enabled && snapshot.qsoProgress == QsoProgress::Report))
        && snapshot.specOp != SpecOp::HOUND
        && static_cast<unsigned>(qAbs(snapshot.txFrequency - frequency)) <= stopTolerance
        && messageWords.at(2) != "DE"
        && !messageWords.at(2).startsWith("CQ") && !messageWords.at(2).startsWith("QRZ")
        && !isOurCall(messageWords.at(2), snapshot)
        && isPartner(messageWords.at(3), message, snapshot)) {
      appendEffect(plan, QsoReactionEffect::Kind::YieldTxForQrm);
      appendEffect(plan, QsoReactionEffect::Kind::LogStopped);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "reply from QSO partner appears directed to another caller";
      return plan;
    }

    if (hasUnresolvedQsoCall(message)
        && !sameStation(messageWords.value(1), snapshot.baseCall)) {
      plan.reason = "structured message has unresolved QSO calls";
      return plan;
    }

    bool const acceptable73 = isAcceptableFreeText73(message, messageWords, snapshot);
    bool const directlyForUs = isOurCall(messageWords.at(2), snapshot)
      && (isPartner(messageWords.at(3), message, snapshot) || euVhfSerial);
    bool const rr73Style = messageWords.at(1) == snapshot.baseCall;
    bool const type2Or73 = withinTolerance
      && (acceptable73 || (messageWords.at(2) == "DE"
                           && isPartner(messageWords.at(3), message, snapshot)));
    bool const autoReplyForUs = snapshot.callingCq && snapshot.autoReply
      && ((withinTolerance && messageWords.at(2) == "DE")
          || isOurCall(messageWords.at(2), snapshot));
    if (snapshot.specOp != SpecOp::FOX && snapshot.autoEnabled && snapshot.autoSequenceEnabled
        && ((!snapshot.callingCq && !snapshot.sentFirst73
             && (directlyForUs || rr73Style || type2Or73))
            || autoReplyForUs)) {
      appendEffect(plan, QsoReactionEffect::Kind::ProcessSyntheticMessageNow);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "message advances auto sequence";
    } else {
      plan.reason = "message does not advance auto sequence";
    }
    return plan;
  }

  QsoReactionPlan planHoundReply(DecodedText const& message, QsoReactionSnapshot const& snapshot)
  {
    QsoReactionPlan plan;
    if (snapshot.mode != "FT8" || snapshot.specOp != SpecOp::HOUND
        || !message.hasValidHeader() || message.modeMarker() != "~" || message.isTX()) {
      plan.reason = "message is not a received Hound reply";
      return plan;
    }

    auto const& fields = message.fields();
    if (fields.hasMalformedCalls || !isResolvedCall(fields.senderState)
        || !sameStation(fields.sender, snapshot.dxCall)) {
      plan.reason = "Hound message is not from the selected Fox";
      return plan;
    }

    bool const hasReportRecipient = isResolvedCall(fields.destinationState)
      || fields.destinationState == DecodedCallState::UnresolvedHash;
    bool const acknowledgesUs = isResolvedCall(fields.acknowledgedRecipientState)
      && sameStation(fields.acknowledgedRecipient, snapshot.myCall)
      && hasReportRecipient && message.payloadWords().size() == 5
      && fields.exchangeWords.size() == 1 && isSignedReport(fields.exchange);
    bool const addressedToUs = isResolvedCall(fields.destinationState)
      && sameStation(fields.destination, snapshot.myCall);
    if (acknowledgesUs || (addressedToUs && snapshot.houndReplyAvailable
                           && fields.exchange == "RR73" && fields.exchangeWords.size() == 1)) {
      appendEffect(plan, QsoReactionEffect::Kind::ClickStopTx);
      appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "Fox acknowledges the Hound";
    }

    if (!addressedToUs || !snapshot.houndReplyAvailable) return plan;
    if (fields.exchangeWords.size() == 1 && isSignedReport(fields.exchange)) {
      QsoReactionEffect effect;
      effect.kind = QsoReactionEffect::Kind::PrepareHoundReply;
      effect.text = fields.exchange;
      effect.intValue = message.frequencyOffset();
      plan.effects.append(effect);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "Fox report prepares the Hound reply";
    } else if (fields.exchange != "73" && fields.exchange != "RR73"
               && !fields.exchange.startsWith("R+") && !fields.exchange.startsWith("R-")
               && !fields.exchange.startsWith('+') && !fields.exchange.startsWith('-')
               && fields.acknowledgedRecipient.isEmpty()
               && (message.isStandardMessage() || fields.exchangeWords.isEmpty())) {
      if (message.timeInSeconds() % 30 == 15) {
        plan.disposition = ReactionDisposition::IgnoreDecode;
        plan.reason = "Hound ignores Fox fallback from the wrong time slot";
        return plan;
      }
      appendEffect(plan, QsoReactionEffect::Kind::ProcessSyntheticMessageNow);
      plan.disposition = ReactionDisposition::Reacted;
      plan.reason = "Hound processes a supported Fox message";
    }
    return plan;
  }

  QsoReactionPlan planWaitReplyCall(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                                    WaitDecodeSource source)
  {
    QsoReactionPlan plan;
    if (!message.hasValidHeader() || message.fields().hasMalformedCalls) {
      plan.reason = "invalid decoded message";
      return plan;
    }
    WaitFeatureContext const waitContext {
      snapshot.mode,
      snapshot.specOp,
      snapshot.waitFeaturesEnabled,
      snapshot.autoSequenceChecked,
      !snapshot.hisCall.isEmpty(),
      snapshot.ncccSprint
    };
    bool const fastPolicy = source == WaitDecodeSource::Msk144FastDecoder
      && snapshot.mode == "MSK144";
    bool const slowPolicy = source == WaitDecodeSource::SlowDecoder
      && slow_wait_feature_mode_supported (snapshot.mode);
    if ((!fastPolicy && !slowPolicy) || snapshot.hisCall.isEmpty()) {
      plan.reason = "decoder source does not match Wait policy";
      return plan;
    }
    if (snapshot.tuning) {
      plan.reason = "tuning does not accept Wait messages";
      return plan;
    }
    if (snapshot.specOp == SpecOp::NONE && snapshot.waitStationIgnored) {
      plan.reason = "selected station is ignored";
      return plan;
    }

    bool const nccc = slowPolicy && nccc_sprint_auto_reply (waitContext);
    if (!snapshot.waitFeaturesEnabled && !nccc
        && !(fastPolicy && snapshot.waitAndCallControlChecked)) {
      plan.reason = "Wait features are not active";
      return plan;
    }

    auto const& fields = message.fields();
    if (!isSelectedStation(fields.sender, snapshot.hisCall, snapshot.mode, snapshot.specOp,
                           !fields.acknowledgedRecipient.isEmpty())) {
      plan.reason = "Wait message is not from the selected station";
      return plan;
    }
    bool const direct = isOurCall(fields.destination, snapshot);

    if (nccc && direct && fields.exchange == "R" && !snapshot.hisGrid.isEmpty()
        && fields.grid.left(4) == snapshot.hisGrid.left(4)) {
      if (snapshot.loggingEnabled) appendEffect(plan, QsoReactionEffect::Kind::RequestLogQso);
      appendIntEffect(plan, QsoReactionEffect::Kind::ScheduleStopTx, 500);
      plan.disposition = ReactionDisposition::Reacted;
    }

    bool const fullDuplexBlocked = fastPolicy && snapshot.fullDuplexEnabled && snapshot.txing;
    bool const reply = direct && fields.exchange != "73" && !fullDuplexBlocked
      && ((snapshot.waitFeaturesEnabled && !snapshot.autoButtonChecked) || nccc);

    if (reply && slowPolicy && snapshot.specOp == SpecOp::HOUND
        && message.timeInSeconds() % 30 == 15) {
      plan.disposition = ReactionDisposition::IgnoreDecode;
      plan.reason = "hound ignores slow decode from wrong time slot";
      return plan;
    }

    if (reply) {
      appendEffect(plan, QsoReactionEffect::Kind::ResetWatchdog);
      appendEffect(plan, QsoReactionEffect::Kind::ProcessAutomaticSelectionNow);
      appendBoolEffect(plan, QsoReactionEffect::Kind::SetAutoEnabled, true);
      if (slowPolicy && snapshot.waitAndCallControlChecked && !snapshot.autoButtonChecked)
        appendEffect(plan, QsoReactionEffect::Kind::DisableWaitAndCallControl);
      if (nccc) {
        appendEffect(plan, QsoReactionEffect::Kind::RequestLogQsoUnlessSuppressed);
      } else if (snapshot.waitFeaturesEnabled) {
        appendIntEffect(plan, QsoReactionEffect::Kind::StartWaitReplyTimer,
                        int((fastPolicy ? 12000.0 : 8000.0) * snapshot.trPeriod));
      }
      plan.disposition = ReactionDisposition::Reacted;
    }

    bool const opening = (fields.cq && isCqFrom(fields.sender, snapshot.hisCall, snapshot))
      || fields.exchange == "RR73"
      || fields.exchange == "RRR" || fields.exchange == "73";
    bool const initialCall = (snapshot.selectedTxMessage == 1 && snapshot.qsoProgress <= QsoProgress::Replying)
      || (!snapshot.tx1Enabled && snapshot.selectedTxMessage == 2 && snapshot.qsoProgress <= QsoProgress::Report);
    if (!direct && opening && !fullDuplexBlocked && snapshot.waitAndCall
        && (!snapshot.autoButtonChecked || initialCall) && snapshot.waitCallTransmissionsRemaining > 0
        && snapshot.specOp != SpecOp::FOX && snapshot.autoSequenceChecked && snapshot.waitFeaturesEnabled) {
      if (!snapshot.noWaitAndCall) {
        if (slowPolicy) appendBoolEffect(plan, QsoReactionEffect::Kind::SetBlockRightDisplay, true);
        appendEffect(plan, QsoReactionEffect::Kind::ProcessAutomaticSelectionNow);
        appendBoolEffect(plan, QsoReactionEffect::Kind::SetAutoEnabled, true);
        appendBoolEffect(plan, QsoReactionEffect::Kind::SetNoWaitAndCall, true);
        appendIntEffect(plan, QsoReactionEffect::Kind::StartWaitCallTimer,
                        int((2000.0 * snapshot.waitCallTransmissionsRemaining + 200.0) * snapshot.trPeriod));
        plan.disposition = ReactionDisposition::WaitCallOpening;
      } else if (fastPolicy && appendCallFrequencyAndPeriod(message, snapshot, plan, true)) {
        plan.disposition = ReactionDisposition::WaitCallOpening;
      }
    }

    if (plan.disposition == ReactionDisposition::NoReaction) {
      plan.reason = "message does not match Wait and Reply or Wait and Call";
    } else if (plan.reason.isEmpty()) {
      plan.reason = "message triggers Wait and Reply or Wait and Call";
    }
    return plan;
  }
}
