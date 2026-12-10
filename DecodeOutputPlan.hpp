#ifndef DECODEOUTPUTPLAN_HPP
#define DECODEOUTPUTPLAN_HPP

#include "Decoder/decodedtext.h"
#include "AutoRespondPolicy.hpp"
#include "SpecialOperatingActivity.hpp"

#include <QByteArray>
#include <QDate>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace DecodeOutputPlan
{
  class BandActivityPeriod
  {
  public:
    bool begin (QDate date, QString const& timestamp, QString const& mode)
    {
      if (date_ == date && timestamp_ == timestamp && mode_ == mode) return false;
      date_ = date;
      timestamp_ = timestamp;
      mode_ = mode;
      separator_pending_ = true;
      return true;
    }

    bool separatorPending () const {return separator_pending_;}
    void separatorInserted () {separator_pending_ = false;}

  private:
    QDate date_;
    QString timestamp_;
    QString mode_;
    bool separator_pending_ {false};
  };

  enum class ActionKind
  {
    ShowQsyMessage,
    AccumulateFoxActivity,
    IncrementDecodeCount,
    WriteAll,
    UploadWsprSpot,
    UpdateArrlActivity,
    FlushFoxActivity
  };

  struct Action
  {
    ActionKind kind;
    QString text;
  };

  struct PreparationContext
  {
    QString mode;
    SpecialOperatingActivity specOp {SpecialOperatingActivity::NONE};
    QString myCall;
    bool qsyEnabled {false};
    bool activeStationsAvailable {false};
    bool activeStationsWantedOnly {false};
    bool displayPoints {false};
    bool noOwnCall {false};
    bool diskData {false};
    bool noA7Decodes {false};
    bool multithreadFt8 {false};
    int ft8DecoderStart {0};
    quint64 nominalFrequency {0};
    bool reduceFalseDecodes {false};
    QSet<QString> earlyDecodeKeys;
  };

  enum class LineDisposition
  {
    Decode,
    Finish,
    Ignore
  };

  struct PreparedLine
  {
    LineDisposition disposition {LineDisposition::Decode};
    QByteArray rawLine;
    QByteArray normalizedLine;
    QString decodedOriginal;
    QString decodedForLogic;
    DecodedText originalMessage {QString {}};
    DecodedText logicMessage {QString {}};
    bool averaged {false};
    int averageCount {0};
    bool haveFrequencySpread {false};
    float frequencySpread {0.0f};
    // Finish-disposition fields parsed from <DecodeFinished>.
    bool batchHasDecodes {false};
    int q65SingleDecodes {0};
    int q65AveragedDecodes {0};
    QString reason;
    QVector<Action> actions;
  };

  struct KeywordFilterContext
  {
    QString mode;
    SpecialOperatingActivity specOp {SpecialOperatingActivity::NONE};
    bool alreadyFiltered {false};
    bool filterBySecondWord {false};
    bool alwaysPass {false};
    QStringList passKeywords;
    bool blacklistEnabled {false};
    QStringList blacklistKeywords;
    bool whitelistEnabled {false};
    QStringList whitelistKeywords;
    bool waitAndPounceOnly {false};
    bool bypass {false};
    bool pounce {false};
    AutoRespondPolicy respondPolicy {AutoRespondPolicy::None};
  };

  struct KeywordFilterDecision
  {
    bool filtered {false};
    bool continueProcessing {true};
    bool alwaysPassed {false};
    bool resetPounceScores {false};
    QString selectedWord;
    QString reason;
    QString ruleKey;
    bool whitelistMatched {false};
  };

  struct VisibilityFilterContext
  {
    bool alreadyFiltered {false};
    bool alwaysPassed {false};
    bool bypass {false};
    bool hideTerritory1 {false};
    bool hideTerritory2 {false};
    bool hideTerritory3 {false};
    bool hideTerritory4 {false};
    QString territory1;
    QString territory2;
    QString territory3;
    QString territory4;
    bool hideWorkedBefore {false};
    bool hideEurope {false};
    bool hideAsia {false};
    bool hideNorthAmerica {false};
    bool hideSouthAmerica {false};
    bool hideAfrica {false};
    bool hideOceania {false};
    bool hideAntarctica {false};
    bool hideIgnored {false};
    QString ignoreList;
    bool hideWorkedToday {false};
    bool includeYesterday {false};
    QString txLog;
    QString today;
    QString yesterday;
    // Lazy resolvers so expensive logbook lookups run only when a matching
    // hide filter is enabled and the message was not always-passed.
    std::function<QString (QString const& deCall)> countryName;
    std::function<QString (QString const& deCall)> continent;
    std::function<bool (QString const& deCall, QString const& deGrid)> workedBeforeOnBand;
  };

  struct VisibilityFilterDecision
  {
    bool filtered {false};
    QString reason;
    QString ruleKey;
  };

  struct SelectionFilterContext
  {
    bool ignoreListed {false};
    bool ignoreWorkedOnBand {false};
    bool ignoreWorkedToday {false};
    bool includeYesterday {false};
    bool bypass {false};
    QString ignoreList;
    QString txLog;
    QDate todayUtc;
  };

  struct SelectionExclusions
  {
    bool listed {false};
    bool workedOnBand {false};
    bool workedRecently {false};

    bool excluded () const {return listed || workedOnBand || workedRecently;}
  };

  SelectionExclusions selectionExclusions (QString const& sender, bool workedOnBand,
                                           SelectionFilterContext const& context);
  bool workedRecentlyInTxLog (QString const& txLog, QString const& sender, QDate const& today, bool includeYesterday);

  struct ExperimentalFilterContext
  {
    QString mode;
    bool multithreadFt8 {false};
    bool reduceFalseDecodes {false};
    // Contents of the shipped ALLCALL7.TXT callsign database.
    QString allCallsigns;
    bool alreadyFiltered {false};
  };

  struct ExperimentalFilterDecision
  {
    bool filtered {false};
    QString reason;
  };

  struct RoutingContext
  {
    QString mode;
    SpecialOperatingActivity specOp {SpecialOperatingActivity::NONE};
    QString myCall;
    QString baseCall;
    QString hisCall;
    int rxFrequency {0};
    int wideGraphRxFrequency {0};
    int q65Tolerance {10};
    bool enableVhfFeatures {false};
    bool includeAveragingVisible {false};
    bool includeAveraging {false};
    bool blockRightDisplay {false};
  };

  struct RoutingDecision
  {
    bool forUs {false};
    bool displayRight {false};
    bool competingFoxReport {false};
  };

  struct FoxReportContext
  {
    QString myCall;
    QStringList activeHounds;
  };

  struct FoxReportDecision
  {
    QString houndCall;
    QString report;
    QString reason;
  };

  QString duplicateKey(DecodedText const& message);
  PreparedLine prepareLine(QByteArray const& rawLine, PreparationContext const& context);
  ExperimentalFilterDecision decideExperimentalFilter(DecodedText const& message,
                                                      ExperimentalFilterContext const& context);
  bool ignoreListContains (QStringView entries, QStringView callsign);
  KeywordFilterDecision decideKeywordFilter(DecodedText const& message,
                                            KeywordFilterContext const& context);
  VisibilityFilterDecision decideVisibilityFilter(DecodedText const& message,
                                                  VisibilityFilterContext const& context);
  bool workedRecentlyInTxLog(QString const& txLog, QString const& call,
                             QString const& today, QString const& yesterday,
                             bool includeYesterday);
  bool shouldDisplayLeft(bool averaged, QString const& mode, SpecialOperatingActivity specOp,
                         bool filtered, bool filtersForWaitAndPounceOnly);
  RoutingDecision decideRouting(DecodedText const& originalMessage, DecodedText const& displayMessage,
                                bool averaged, RoutingContext const& context);
  FoxReportDecision decideFoxReport(DecodedText const& message, FoxReportContext const& context);
  bool shouldPostPsk(QString const& mode, SpecialOperatingActivity specOp, bool superFox,
                     bool standardMessage, bool bandPostingAllowed);
  QVector<Action> finishBatchActions(QString const& mode, SpecialOperatingActivity specOp,
                                     bool activeStationsAvailable, QString const& accumulatedDecodes);
}

#endif // DECODEOUTPUTPLAN_HPP
