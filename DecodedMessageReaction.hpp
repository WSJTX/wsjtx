#ifndef DECODEDMESSAGEREACTION_HPP
#define DECODEDMESSAGEREACTION_HPP

#include "QsoProgress.hpp"
#include "QsoCompletionPhase.hpp"
#include "Radio.hpp"
#include "SpecialOperatingActivity.hpp"
#include "AutoRespondPolicy.hpp"
#include "WaitFeaturePolicy.hpp"

#include <functional>
#include <QString>
#include <QStringList>
#include <QVector>

class DecodedText;

namespace DecodedMessageReaction
{
  enum class ReactionDisposition
  {
    NoReaction,
    Reacted,
    IgnoreDecode,
    WaitCallOpening  // Auto Seq must not yield to the closing message that opened this call.
  };

  enum class WaitDecodeSource
  {
    SlowDecoder,
    Msk144FastDecoder
  };

  enum class AutoSequencePhase
  {
    StandardDecode,
    LegacyShortMessage
  };

  enum class ContestHint
  {
    EuVhf,
    FieldDay,
    Rtty
  };

  enum class SelectionOrigin
  {
    None,
    ManualLeftPane,
    ManualRightPane,
    Synthetic,
    AutomaticSelection,
    Udp
  };

  struct KeyboardModifiers
  {
    bool shift {false};
    bool ctrl {false};
    bool alt {false};
  };

  struct QsoCompletionSnapshot
  {
    QsoCompletionPhase phase {QsoCompletionPhase::Ordinary};
    bool logRequested {false};
    QString call {};
    bool confirmed {false};
  };

  struct QsoReactionSnapshot
  {
    QString mode;
    SpecialOperatingActivity specOp {SpecialOperatingActivity::NONE};
    QString myCall;
    QString baseCall;
    QString dxCall;
    QString hisCall;
    QString hisGrid;
    AutoRespondPolicy respondPolicy {AutoRespondPolicy::None};
    double trPeriod {60.0};
    Radio::Frequency nominalFrequency {0u};
    int rxFrequency {0};
    int txFrequency {0};

    QsoProgress qsoProgress {QsoProgress::Calling};
    int selectedTxMessage {0};
    int currentMessageType {0};
    bool sentReport {false};
    bool shortMessages {false};
    bool sendRr73 {false};
    bool transmitting {false};
    bool tuning {false};
    bool transmittingSignoff {false};

    bool doubleClicked {false};
    bool doubleClickAfterCqFrequency {false};
    SelectionOrigin selectionOrigin {SelectionOrigin::None};
    KeyboardModifiers modifiers;

    bool fastMode {false};
    bool transceiverOnline {false};
    bool nominalQsyAllowed {false};
    bool enableVhfFeatures {false};
    bool holdTxFrequency {false};
    bool rxFrequencyEnabled {true};
    bool tx1Enabled {true};
    bool txFirst {false};

    bool autoEnabled {false};
    bool autoButtonChecked {false};
    bool autoReply {false};
    bool callingCq {false};
    bool sentFirst73 {false};
    bool autoSequenceEnabled {false};
    bool autoSequenceChecked {false};
    bool quickCall {false};
    bool repeatTx {false};
    bool houndReplyAvailable {false};

    bool loggingEnabled {false};
    bool contestHintShown {false};
    bool ncccSprint {false};
    int tx73Count {0};
    QsoCompletionSnapshot completion;

    bool waitFeaturesEnabled {false};
    bool waitStationIgnored {false};
    bool waitAndCall {false};
    bool noWaitAndCall {false};
    int waitCallTransmissionsRemaining {wait_and_call_max_transmissions};
    bool waitAndCallControlChecked {false};
    bool fullDuplexEnabled {false};
    bool txing {false};

  };

  struct QsoReactionEffect
  {
    enum class Kind
    {
      SetRxFrequency,
      SetTxFrequency,
      DisarmAutoRespondSelection,
      ApplyFastCqQsy,
      RejectNominalQsy,
      SetTxFirst,
      // Keep setTxMsg(), raw index assignment, checked-state changes, and clicks distinct;
      // each has different synchronous signal behavior in MainWindow.
      SetTxMessage,
      SetTxMessageIndex,
      CheckTxMessage,
      ClickTxMessage,
      SetQsoProgress,
      SetDxCall,
      ClearDxGrid,
      SetDxGrid,
      SetReport,
      SetReceivedExchange,
      SetCallingCq,
      SetMaxPoints,
      SetRestart,
      SetDoubleClicked,
      SetDoubleClickAfterCqFrequency,
      SetTuMessage,
      SetNextCall,
      SetNoLogging,
      SetNoWaitAndCall,
      SetBlockRightDisplay,
      SetAutoEnabled,
      RefreshQsoPaneIfChanged,
      LookupDecodedGrid,
      Lookup,
      CaptureHisGrid,
      ExtractReceivedReport,
      GenerateStandardMessages,
      RecordRr73Received,
      RecordFinalConfirmation,
      RequestLogQso,
      RequestLogQsoUnlessSuppressed,
      CeaseAutoTx,
      ScheduleRepeatFinish,
      FinishRepeat,
      StopTx,
      ClickStopTx,
      YieldTxForQrm,
      LogStopped,
      StartTxAgainTimer,
      ResetWatchdog,
      StopWaitCallTimer,
      DisableWaitAndCallControl,
      StartWaitReplyTimer,
      StartWaitCallTimer,
      ScheduleStopTx,
      ScheduleNcccAutoReset,
      ScheduleNoLoggingReset,
      ScheduleAutoFlagOff,
      QueueContestHint,
      ProcessSyntheticMessageNow,
      ProcessAutomaticSelectionNow,
      PrepareHoundReply
    };

    Kind kind;
    int intValue {0};
    Radio::Frequency frequency {0u};
    QString text;
    bool boolValue {false};
    bool userInitiated {false};
    QsoProgress progress {QsoProgress::Calling};
    ContestHint contestHint {ContestHint::EuVhf};
  };

  struct QsoReactionPlan
  {
    // Plans are deterministic for their inputs, but are one-shot ordered imperative scripts.
    // Effects must never be reordered, replayed, or batched. ProcessSyntheticMessageNow takes
    // a fresh live snapshot after every preceding effect has been applied.
    ReactionDisposition disposition {ReactionDisposition::NoReaction};
    QString reason;
    QVector<QsoReactionEffect> effects;
  };

  // Whether a decoded call is the selected station, or our own call. In the modes that send full
  // calls, W1AW/4GA and W1AW/5MS are different stations. /P, /R and similar are ignored, and a
  // decoded base call matches any prefix or suffix, since some messages carry no more than that.
  // Other modes and Hound operation compare base calls only. A Fox sends its full call in dual
  // messages (RR73 to one station, a report to another) but its base call in single ones: with
  // dualMessage, a full call also matches a selected base call.
  bool isSelectedStation(QString const& receivedCall, QString const& selectedCall,
                         QString const& mode, SpecialOperatingActivity specOp,
                         bool dualMessage = false);

  // The part of a call that tells stations apart under the same rule.
  QString stationIdentity(QString const& call, QString const& mode, SpecialOperatingActivity specOp);

  bool isFinal73ForOperator(DecodedText const& message, QString const& myCall);
  bool isOtherHoundReport(QStringList const& messageWords);

  bool shouldDeferAutoTxStopAfterRrr(QString const& mode, bool repeatTx, bool sendRr73);
  void applyAutoTxStopAfterLogging(QString const& mode, bool repeatTx, bool sendRr73,
                                   std::function<void()> stopAutoTx);

  QsoReactionPlan planProcessMessage(DecodedText const& message, QsoReactionSnapshot const& snapshot);
  QsoReactionPlan planAutoSequence(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                                   AutoSequencePhase phase, unsigned startTolerance,
                                   unsigned stopTolerance);
  QsoReactionPlan planWaitReplyCall(DecodedText const& message, QsoReactionSnapshot const& snapshot,
                                    WaitDecodeSource source);
  QsoReactionPlan planHoundReply(DecodedText const& message, QsoReactionSnapshot const& snapshot);
}

#endif // DECODEDMESSAGEREACTION_HPP
