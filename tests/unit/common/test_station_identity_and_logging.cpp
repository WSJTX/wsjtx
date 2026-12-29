#include <QtTest>

#include <cmath>
#include <limits>
#include <QSettings>
#include <QTemporaryDir>

#include "LoggingPreferences.hpp"
#include "StationIdentity.hpp"

class TestStationIdentityAndLogging final : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase ()
  {
    qRegisterMetaType<IARURegions::Region> ("IARURegions::Region");
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    qRegisterMetaTypeStreamOperators<IARURegions::Region> ("IARURegions::Region");
#endif
  }

  void maidenhead_coordinate_helpers ()
  {
    double lat {0.};
    double lon {0.};
    QVERIFY (!grid_centre (QStringLiteral ("FN4"), lat, lon));
    QVERIFY (!grid_centre (QStringLiteral ("ZZ99"), lat, lon));
    QVERIFY (!grid_centre (QStringLiteral ("FN\uFF14\uFF12"), lat, lon));

    QVERIFY (grid_centre (QStringLiteral ("FN42"), lat, lon));
    double lat_mm {0.};
    double lon_mm {0.};
    QVERIFY (grid_centre (QStringLiteral ("FN42mm"), lat_mm, lon_mm));
    QCOMPARE (lat, lat_mm);
    QCOMPARE (lon, lon_mm);
    QVERIFY (coordinates_are_grid_centre (QStringLiteral ("FN42"), lat, lon));
    QVERIFY (!coordinates_are_grid_centre (QStringLiteral ("FN42"), lat + 0.05, lon));

    QString round_trip;
    QVERIFY (coordinates_to_grid (lat_mm, lon_mm, round_trip));
    QCOMPARE (round_trip, QStringLiteral ("FN42mm"));

    QString edge_grid;
    QVERIFY (coordinates_to_grid (90., 180., edge_grid));
    QCOMPARE (edge_grid, QStringLiteral ("RR99xx"));
    QVERIFY (coordinates_to_grid (std::nextafter (90., 0.), std::nextafter (180., 0.), edge_grid));
    QCOMPARE (edge_grid, QStringLiteral ("RR99xx"));
    QVERIFY (coordinates_to_grid (-90., -180., edge_grid));
    QCOMPARE (edge_grid, QStringLiteral ("AA00aa"));
    QVERIFY (!coordinates_to_grid (90.1, 0., edge_grid));
    QVERIFY (!coordinates_to_grid (0., -180.1, edge_grid));
    auto const nan = std::numeric_limits<double>::quiet_NaN ();
    auto const inf = std::numeric_limits<double>::infinity ();
    QVERIFY (!coordinates_to_grid (nan, 0., edge_grid));
    QVERIFY (!coordinates_to_grid (0., nan, edge_grid));
    QVERIFY (!coordinates_to_grid (inf, 0., edge_grid));
    QVERIFY (!coordinates_to_grid (0., -inf, edge_grid));
  }

  void station_identity_dynamic_grid_and_precision ()
  {
    StationIdentityStore store;
    StationIdentitySettings home;
    home.my_callsign = QStringLiteral ("K1ABC");
    home.my_grid = QStringLiteral ("FN42");
    double centre_lat {0.};
    double centre_lon {0.};
    QVERIFY (grid_centre (home.my_grid, centre_lat, centre_lon));
    home.have_home_coordinates = true;
    home.home_latitude = centre_lat;
    home.home_longitude = centre_lon;
    home.region = IARURegions::R2;
    store.commit (home);

    QCOMPARE (store.effective_grid (), QStringLiteral ("FN42"));
    QVERIFY (!store.has_precise_home_coordinates ());

    // Offset home coordinates activate precise-coordinate path.
    home.home_latitude = centre_lat + 0.1;
    store.commit (home);
    QVERIFY (store.has_precise_home_coordinates ());

    // Observed dynamic grid is ignored while dynamic mode is off, and cleared on enable.
    store.set_dynamic_grid (QStringLiteral ("DM79ab"));
    QCOMPARE (store.effective_grid (), QStringLiteral ("FN42"));
    home.use_dynamic_grid = true;
    store.commit (home);
    QVERIFY (store.dynamic_grid ().isEmpty ());
    QCOMPARE (store.effective_grid (), QStringLiteral ("FN42"));
    QVERIFY (store.has_precise_home_coordinates ());

    // Short dynamic grid is ignored; valid grid overrides and suppresses home precision.
    store.set_dynamic_grid (QStringLiteral ("DM7"));
    QCOMPARE (store.effective_grid (), QStringLiteral ("FN42"));
    store.set_dynamic_grid (QStringLiteral ("  DM79ab  "));
    QCOMPARE (store.effective_grid (), QStringLiteral ("DM79ab"));
    QVERIFY (!store.has_precise_home_coordinates ());

    // Out-of-range home coordinates are rejected on commit.
    home.home_latitude = 95.;
    store.commit (home);
    QVERIFY (!store.have_home_coordinates ());

    store.set_op_call (QStringLiteral ("W1OP"));
    QCOMPARE (store.op_call (), QStringLiteral ("W1OP"));
  }

  void station_identity_qsettings_round_trip ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("station.ini"), QSettings::IniFormat};

    StationIdentityStore store;
    StationIdentitySettings initial;
    initial.my_callsign = QStringLiteral ("K1ABC");
    initial.my_grid = QStringLiteral ("FN42gv");
    initial.have_home_coordinates = true;
    initial.home_latitude = 42.895;
    initial.home_longitude = -71.456;
    initial.use_dynamic_grid = true;
    initial.op_call = QStringLiteral ("W1OP");
    initial.region = IARURegions::R2;
    store.commit (initial);
    store.save (settings);
    settings.sync ();

    StationIdentityStore reloaded;
    reloaded.load (settings);
    QCOMPARE (reloaded.my_callsign (), QStringLiteral ("K1ABC"));
    QCOMPARE (reloaded.home_grid (), QStringLiteral ("FN42gv"));
    QVERIFY (reloaded.have_home_coordinates ());
    QCOMPARE (reloaded.home_latitude (), 42.895);
    QCOMPARE (reloaded.home_longitude (), -71.456);
    QVERIFY (reloaded.use_dynamic_grid ());
    QCOMPARE (reloaded.op_call (), QStringLiteral ("W1OP"));
    QCOMPARE (reloaded.region (), IARURegions::R2);

    // Clearing coordinates removes HomeLatitude and HomeLongitude keys.
    initial.have_home_coordinates = false;
    store.commit (initial);
    store.save (settings);
    settings.sync ();
    QVERIFY (!settings.contains (QStringLiteral ("Configuration/HomeLatitude")));
    QVERIFY (!settings.contains (QStringLiteral ("Configuration/HomeLongitude")));

    // Invalid or non-numeric persisted coordinates are ignored on load.
    settings.setValue (QStringLiteral ("Configuration/HomeLatitude"), 120.0);
    settings.setValue (QStringLiteral ("Configuration/HomeLongitude"), 0.0);
    reloaded.load (settings);
    QVERIFY (!reloaded.have_home_coordinates ());
    settings.setValue (QStringLiteral ("Configuration/HomeLatitude"), QStringLiteral ("invalid"));
    settings.setValue (QStringLiteral ("Configuration/HomeLongitude"), -71.0);
    reloaded.load (settings);
    QVERIFY (!reloaded.have_home_coordinates ());

    // Missing OpCall defaults to a non-null empty string, matching prior getter behavior.
    QSettings empty_settings {dir.filePath ("empty_station.ini"), QSettings::IniFormat};
    StationIdentityStore empty_store;
    empty_store.load (empty_settings);
    QVERIFY (!empty_store.op_call ().isNull ());
    QVERIFY (empty_store.op_call ().isEmpty ());

    // Reloading clears a stale dynamic grid both on disabled->enabled and enabled->enabled loads.
    empty_store.set_dynamic_grid (QStringLiteral ("DM79ab"));
    empty_settings.setValue (QStringLiteral ("Configuration/MyGrid"), QStringLiteral ("FN42"));
    empty_settings.setValue (QStringLiteral ("Configuration/AutoGrid"), true);
    empty_store.load (empty_settings);
    QVERIFY (empty_store.dynamic_grid ().isEmpty ());
    QCOMPARE (empty_store.effective_grid (), QStringLiteral ("FN42"));

    empty_store.set_dynamic_grid (QStringLiteral ("DM79ab"));
    QCOMPARE (empty_store.effective_grid (), QStringLiteral ("DM79ab"));
    empty_store.load (empty_settings);
    QVERIFY (empty_store.dynamic_grid ().isEmpty ());
    QCOMPARE (empty_store.effective_grid (), QStringLiteral ("FN42"));
  }

  void logging_preferences_qsettings_and_invariants ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("logging.ini"), QSettings::IniFormat};

    LoggingPreferences defaults;
    defaults.load (settings);
    QVERIFY (!defaults.log_as_rtty);
    QVERIFY (!defaults.report_in_comments);
    QVERIFY (!defaults.spec_op_in_comments);
    QVERIFY (!defaults.prompt_to_log);
    QVERIFY (defaults.auto_log);
    QVERIFY (defaults.contesting_only);
    QVERIFY (!defaults.zz00);
    QVERIFY (!defaults.log_4_digit_grids);

    // One-hot round-trip verifies every individual legacy Configuration key
    // cannot be swapped with any other flag.
    struct FlagSpec
    {
      bool LoggingPreferences::* member;
      char const * key;
    };
    FlagSpec const flags[] = {
      {&LoggingPreferences::log_as_rtty, "Configuration/toRTTY"},
      {&LoggingPreferences::report_in_comments, "Configuration/dBtoComments"},
      {&LoggingPreferences::spec_op_in_comments, "Configuration/specOptoComments"},
      {&LoggingPreferences::prompt_to_log, "Configuration/PromptToLog"},
      {&LoggingPreferences::auto_log, "Configuration/AutoLog"},
      {&LoggingPreferences::contesting_only, "Configuration/ContestingOnly"},
      {&LoggingPreferences::zz00, "Configuration/ZZ00"},
      {&LoggingPreferences::log_4_digit_grids, "Configuration/Log4digitGrids"},
    };

    for (auto const& target : flags)
      {
        LoggingPreferences one_hot {};
        one_hot.auto_log = false;
        one_hot.contesting_only = false;
        one_hot.*(target.member) = true;
        one_hot.save (settings);
        settings.sync ();

        for (auto const& check : flags)
          {
            QCOMPARE (settings.value (QLatin1String {check.key}).toBool (),
                      check.member == target.member);
          }

        LoggingPreferences reloaded;
        reloaded.load (settings);
        for (auto const& check : flags)
          {
            QCOMPARE (reloaded.*(check.member), check.member == target.member);
          }
      }

    // Both PromptToLog and AutoLog enabled in QSettings resolves to AutoLog only.
    LoggingPreferences reloaded;
    settings.setValue (QStringLiteral ("Configuration/PromptToLog"), true);
    settings.setValue (QStringLiteral ("Configuration/AutoLog"), true);
    reloaded.load (settings);
    QVERIFY (!reloaded.prompt_to_log);
    QVERIFY (reloaded.auto_log);
  }
};

QTEST_GUILESS_MAIN (TestStationIdentityAndLogging)

#include "test_station_identity_and_logging.moc"
