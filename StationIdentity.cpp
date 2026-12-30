#include "StationIdentity.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QSettings>
#include <QVariant>

#include "SettingsGroup.hpp"

bool grid_centre (QString grid, double& lat, double& lon)
{
  grid = grid.trimmed ();
  if (grid.size () < 4) return false;
  grid = grid.left (6);
  if (grid.size () < 6) grid += "mm";
  if (grid.size () != 6) return false;
  grid[0] = grid[0].toUpper ();
  grid[1] = grid[1].toUpper ();
  grid[4] = grid[4].toLower ();
  grid[5] = grid[5].toLower ();
  if (grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R'
      || grid[2] < '0' || grid[2] > '9' || grid[3] < '0' || grid[3] > '9'
      || grid[4] < 'a' || grid[4] > 'x' || grid[5] < 'a' || grid[5] > 'x') return false;
  auto west = 180. - 20. * (grid[0].unicode () - 'A')
    - 2. * (grid[2].unicode () - '0')
    - 5. * ((grid[4].unicode () - 'a') + .5) / 60.;
  lat = -90. + 10. * (grid[1].unicode () - 'A')
    + (grid[3].unicode () - '0')
    + 2.5 * ((grid[5].unicode () - 'a') + .5) / 60.;
  lon = -west;
  return true;
}

bool coordinates_are_grid_centre (QString const& grid, double lat, double lon)
{
  double centre_lat, centre_lon;
  return grid_centre (grid, centre_lat, centre_lon)
    && std::abs (lat - centre_lat) < 1.e-6 && std::abs (lon - centre_lon) < 1.e-6;
}

bool coordinates_to_grid (double lat, double lon, QString& grid)
{
  if (!std::isfinite (lat) || !std::isfinite (lon)
      || lat < -90. || lat > 90. || lon < -180. || lon > 180.) return false;

  auto x = lon + 180.;
  auto y = lat + 90.;
  if (x >= 360.) x = std::nextafter (360., 0.);
  if (y >= 180.) y = std::nextafter (180., 0.);
  int field_lon = std::clamp (static_cast<int> (std::floor (x / 20.)), 0, 17);
  int field_lat = std::clamp (static_cast<int> (std::floor (y / 10.)), 0, 17);
  x -= field_lon * 20.;
  y -= field_lat * 10.;
  int square_lon = std::clamp (static_cast<int> (std::floor (x / 2.)), 0, 9);
  int square_lat = std::clamp (static_cast<int> (std::floor (y)), 0, 9);
  x -= square_lon * 2.;
  y -= square_lat;
  int sub_lon = std::clamp (static_cast<int> (std::floor (x * 12.)), 0, 23);
  int sub_lat = std::clamp (static_cast<int> (std::floor (y * 24.)), 0, 23);

  grid.clear ();
  grid += QChar::fromLatin1 (static_cast<char> ('A' + field_lon));
  grid += QChar::fromLatin1 (static_cast<char> ('A' + field_lat));
  grid += QChar::fromLatin1 (static_cast<char> ('0' + square_lon));
  grid += QChar::fromLatin1 (static_cast<char> ('0' + square_lat));
  grid += QChar::fromLatin1 (static_cast<char> ('a' + sub_lon));
  grid += QChar::fromLatin1 (static_cast<char> ('a' + sub_lat));
  return true;
}

void StationIdentityStore::load (QSettings& root)
{
  SettingsGroup g {&root, "Configuration"};
  StationIdentitySettings loaded;
  loaded.my_callsign = root.value ("MyCall", QString {}).toString ();
  loaded.my_grid = root.value ("MyGrid", QString {}).toString ();
  loaded.have_home_coordinates = root.contains ("HomeLatitude") && root.contains ("HomeLongitude");
  if (loaded.have_home_coordinates)
    {
      bool lat_ok {false};
      bool lon_ok {false};
      loaded.home_latitude = root.value ("HomeLatitude").toDouble (&lat_ok);
      loaded.home_longitude = root.value ("HomeLongitude").toDouble (&lon_ok);
      loaded.have_home_coordinates = lat_ok && lon_ok
        && std::isfinite (loaded.home_latitude) && std::isfinite (loaded.home_longitude)
        && loaded.home_latitude >= -90. && loaded.home_latitude <= 90.
        && loaded.home_longitude >= -180. && loaded.home_longitude <= 180.;
    }
  loaded.use_dynamic_grid = root.value ("AutoGrid", false).toBool ();
  loaded.op_call = root.value ("OpCall", QStringLiteral ("")).toString ();
  loaded.region = root.value ("Region", QVariant::fromValue (IARURegions::ALL)).value<IARURegions::Region> ();
  dynamic_grid_.clear ();
  commit (std::move (loaded));
}

void StationIdentityStore::save (QSettings& root) const
{
  SettingsGroup g {&root, "Configuration"};
  root.setValue ("MyCall", settings_.my_callsign);
  root.setValue ("MyGrid", settings_.my_grid);
  if (settings_.have_home_coordinates)
    {
      root.setValue ("HomeLatitude", settings_.home_latitude);
      root.setValue ("HomeLongitude", settings_.home_longitude);
    }
  else
    {
      root.remove ("HomeLatitude");
      root.remove ("HomeLongitude");
    }
  root.setValue ("OpCall", settings_.op_call);
  root.setValue ("Region", QVariant::fromValue (settings_.region));
  root.setValue ("AutoGrid", settings_.use_dynamic_grid);
}

void StationIdentityStore::commit (StationIdentitySettings next)
{
  if (next.use_dynamic_grid && !settings_.use_dynamic_grid)
    {
      // Turning dynamic grid on clears any stale locator so only the next update applies.
      dynamic_grid_.clear ();
    }
  if (next.have_home_coordinates)
    {
      next.have_home_coordinates = std::isfinite (next.home_latitude) && std::isfinite (next.home_longitude)
        && next.home_latitude >= -90. && next.home_latitude <= 90.
        && next.home_longitude >= -180. && next.home_longitude <= 180.;
    }
  settings_ = std::move (next);
}

void StationIdentityStore::set_dynamic_grid (QString const& grid_descriptor)
{
  dynamic_grid_ = grid_descriptor.trimmed ();
}

void StationIdentityStore::set_op_call (QString const& call)
{
  settings_.op_call = call;
}

QString StationIdentityStore::effective_grid () const
{
  if (settings_.use_dynamic_grid && dynamic_grid_.size () >= 4)
    {
      return dynamic_grid_;
    }
  return settings_.my_grid;
}

bool StationIdentityStore::has_precise_home_coordinates () const
{
  // Coordinates that are just the centre of My Grid add no precision, so
  // leave the astronomical calculation on its original grid-based path.
  return settings_.have_home_coordinates
    && !(settings_.use_dynamic_grid && dynamic_grid_.size () >= 4)
    && !coordinates_are_grid_centre (settings_.my_grid, settings_.home_latitude, settings_.home_longitude);
}
