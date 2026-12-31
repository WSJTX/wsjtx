#ifndef STATION_IDENTITY_HPP_
#define STATION_IDENTITY_HPP_

#include <QString>

#include "models/IARURegions.hpp"

class QSettings;

// Centre of a four- or six-character Maidenhead locator, with
// conventional east-positive longitude. Four-character locators are
// treated as their "mm" subsquare, matching grid2deg().
bool grid_centre (QString grid, double& lat, double& lon);

// True when lat/lon are just the centre of the locator, i.e. derived
// from My Grid rather than entered as precise coordinates.
bool coordinates_are_grid_centre (QString const& grid, double lat, double lon);

// Convert conventional signed decimal degrees to a six-character
// Maidenhead locator (east-positive longitude).
bool coordinates_to_grid (double lat, double lon, QString& grid);

struct StationIdentitySettings final
{
  QString my_callsign;
  QString my_grid;
  double home_latitude {0.};
  double home_longitude {0.};
  bool have_home_coordinates {false};
  bool use_dynamic_grid {false};
  QString op_call;
  IARURegions::Region region {IARURegions::ALL};
};

// Owns committed station identity/location settings alongside transient
// dynamic-grid updates so callers do not conflate home profile state
// with live location observations.
class StationIdentityStore final
{
public:
  void load (QSettings& root);
  void save (QSettings& root) const;

  // Commits updated profile settings. Clears any previously observed
  // dynamic grid when dynamic-grid mode transitions from off to on.
  void commit (StationIdentitySettings next);

  void set_dynamic_grid (QString const& grid_descriptor);
  void set_op_call (QString const& call);

  StationIdentitySettings const& settings () const {return settings_;}
  QString const& my_callsign () const {return settings_.my_callsign;}
  QString const& home_grid () const {return settings_.my_grid;}
  QString effective_grid () const;
  bool has_precise_home_coordinates () const;
  bool have_home_coordinates () const {return settings_.have_home_coordinates;}
  double home_latitude () const {return settings_.home_latitude;}
  double home_longitude () const {return settings_.home_longitude;}
  bool use_dynamic_grid () const {return settings_.use_dynamic_grid;}
  QString const& dynamic_grid () const {return dynamic_grid_;}
  QString const& op_call () const {return settings_.op_call;}
  IARURegions::Region region () const {return settings_.region;}

private:
  StationIdentitySettings settings_;
  QString dynamic_grid_;
};

#endif
