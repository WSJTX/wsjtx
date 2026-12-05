#ifndef MESSAGEFILTERLOGIC_HPP
#define MESSAGEFILTERLOGIC_HPP

#include <QString>
#include <QStringList>

#include "AutoRespondPolicy.hpp"
#include "SpecialOperatingActivity.hpp"
#include "logbook/AD1CCty.hpp"

class DecodedText;
class LogBook;

class MessageFilterLogic
{
public:
    struct FilterContext {
        AD1CCty::EntityView entityView {AD1CCty::EntityView::DXCC};
        SpecialOperatingActivity specOp {SpecialOperatingActivity::NONE};
        bool bypass {false};
        bool filtersForWord2 {false};
        bool filtersForWaitAndPounceOnly {false};
        bool alwaysPass {false};
        bool blacklisted {false};
        bool whitelisted {false};
        QStringList passKeywords;
        QStringList blacklistKeywords;
        QStringList whitelistKeywords;
        
        // Geographical/B4 filters
        bool hideTerritory1 {false};
        bool hideTerritory2 {false};
        bool hideTerritory3 {false};
        bool hideTerritory4 {false};
        bool hideB4 {false};
        bool hideEU {false};
        bool hideAS {false};
        bool hideNA {false};
        bool hideSA {false};
        bool hideAF {false};
        bool hideOC {false};
        bool hideAN {false};
        
        QString territory1;
        QString territory2;
        QString territory3;
        QString territory4;
        
        QString currentBand;
        QString mode;

        bool pounce {false};
        AutoRespondPolicy respondPolicy {AutoRespondPolicy::None};
    };

    struct FilterResult {
        bool filtered {false};
        bool shouldReturn {false};
        bool resetPoints {false};
        bool alwaysPassed {false};
        bool whitelistMatched {false};
        QString ruleKey;
    };

    static FilterResult evaluateMSK144(const DecodedText& decodedtext, const FilterContext& ctx, LogBook const* logbook);
};

#endif // MESSAGEFILTERLOGIC_HPP
