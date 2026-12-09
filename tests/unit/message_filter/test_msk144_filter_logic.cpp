#include <QtTest>

#include "MessageFilterVisibility.hpp"
#include "Decoder/decodedtext.h"

class TestMSK144FilterLogic final : public QObject
{
    Q_OBJECT

    using FilterContext = MessageFilterLogic::FilterContext;

    static FilterContext geographyContext()
    {
        FilterContext ctx;
        ctx.mode = "MSK144";
        return ctx;
    }

    static bool hides (DecodedText const& message, FilterContext const& ctx,
                       std::function<QString (QString const&)> countryName,
                       std::function<QString (QString const&)> continent,
                       std::function<bool (QString const&, QString const&)> workedBefore)
    {
        return MessageFilterVisibility::hidesByGeography (message, ctx, countryName, continent, workedBefore);
    }

private slots:
    void territoryHidesMatchingCountry ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.hideTerritory1 = true;
        ctx.territory1 = "United States";

        int lookups = 0;
        auto const filtered = hides (message, ctx,
            [&lookups] (QString const&) { ++lookups; return QString {"United States"}; },
            [] (QString const&) { return QString {"NA"}; },
            [] (QString const&, QString const&) { return false; });

        QVERIFY (filtered);
        QCOMPARE (lookups, 1);
    }

    void territoryDoesNotHideNonMatchingCountry ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.hideTerritory1 = true;
        ctx.territory1 = "Canada";

        auto const filtered = hides (message, ctx,
            [] (QString const&) { return QString {"United States"}; },
            [] (QString const&) { return QString {"NA"}; },
            [] (QString const&, QString const&) { return false; });

        QVERIFY (!filtered);
    }

    void eachTerritorySlotUsesItsOwnEntry ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto hidesSlot = [&message] (int slot) {
            auto ctx = geographyContext ();
            ctx.hideTerritory1 = slot == 1;
            ctx.territory1 = slot == 1 ? QString {"United States"} : QString {};
            ctx.hideTerritory2 = slot == 2;
            ctx.territory2 = slot == 2 ? QString {"United States"} : QString {};
            ctx.hideTerritory3 = slot == 3;
            ctx.territory3 = slot == 3 ? QString {"United States"} : QString {};
            ctx.hideTerritory4 = slot == 4;
            ctx.territory4 = slot == 4 ? QString {"United States"} : QString {};
            return hides (message, ctx,
                [] (QString const&) { return QString {"United States"}; },
                [] (QString const&) { return QString {"NA"}; },
                [] (QString const&, QString const&) { return false; });
        };
        for (int slot = 1; slot <= 4; ++slot) QVERIFY (hidesSlot (slot));
    }

    void continentHidesMatchingCode ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.hideOC = true;

        auto const filtered = hides (message, ctx,
            [] (QString const&) { return QString {"United States"}; },
            [] (QString const&) { return QString {"OC"}; },
            [] (QString const&, QString const&) { return false; });

        QVERIFY (filtered);
    }

    void workedBeforeHidesCallOnBand ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.hideB4 = true;

        int lookups = 0;
        auto const filtered = hides (message, ctx,
            [] (QString const&) { return QString {"United States"}; },
            [] (QString const&) { return QString {"NA"}; },
            [&lookups] (QString const&, QString const&) { ++lookups; return true; });

        QVERIFY (filtered);
        QCOMPARE (lookups, 1);
    }

    void bypassSuppressesGeographyWithoutResolvers ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.bypass = true;
        ctx.hideTerritory1 = true;
        ctx.territory1 = "United States";
        ctx.hideB4 = true;
        ctx.hideOC = true;

        int lookups = 0;
        auto const filtered = hides (message, ctx,
            [&lookups] (QString const&) { ++lookups; return QString {"United States"}; },
            [&lookups] (QString const&) { ++lookups; return QString {"OC"}; },
            [&lookups] (QString const&, QString const&) { ++lookups; return true; });

        QVERIFY (!filtered);
        QCOMPARE (lookups, 0);
    }

    void noGeographyFlagsDoNotFilter ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();

        int lookups = 0;
        auto const filtered = hides (message, ctx,
            [&lookups] (QString const&) { ++lookups; return QString {"United States"}; },
            [&lookups] (QString const&) { ++lookups; return QString {"OC"}; },
            [&lookups] (QString const&, QString const&) { ++lookups; return true; });

        QVERIFY (!filtered);
        QCOMPARE (lookups, 0);
    }

    void emptyResolversDoNotFilter ()
    {
        DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
        auto ctx = geographyContext ();
        ctx.hideTerritory1 = true;
        ctx.territory1 = "United States";
        ctx.hideOC = true;
        ctx.hideB4 = true;

        QVERIFY (!hides (message, ctx, {}, {}, {}));
    }
};

QTEST_MAIN (TestMSK144FilterLogic)

#include "test_msk144_filter_logic.moc"
