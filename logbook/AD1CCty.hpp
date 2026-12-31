#ifndef AD1C_CTY_HPP_
#define AD1C_CTY_HPP_

#include <QObject>
#include <QDebug>
#include "DataDirectories.hpp"
#include "pimpl_h.hpp"

class QString;

//
// AD1CCty  - Fast  access database  of Jim  Reisert, AD1C's,  cty.dat
// 						entity and entity override information file.
// 
class AD1CCty final
  : public QObject
{
  Q_OBJECT

public:
  //
  // Continent enumeration
  // 
  enum class Continent {UN, AF, AN, AS, EU, NA, OC, SA};
  static Continent continent (QString const& continent_id);
  static char const * continent (Continent);
  Q_ENUM (Continent)

  enum class EntityView { DXCC, WAE };

  struct EntityIdentity
  {
    QString name;
    QString abbreviated_name;
    QString primary_prefix;
    bool WAE_only {false};
  };

  struct Record
  {
    explicit Record ();

    // Use the WAE identity when the requested DXCC identity is unknown.
    EntityIdentity const& identity (EntityView view) const;
    QString display_name (EntityView view) const;

    EntityIdentity dxcc;
    EntityIdentity wae;

    // Geography follows the WAE match, including any alias overrides.
    Continent continent;
    int CQ_zone;
    int ITU_zone;
    float latitude;
    float longtitude;
    int UTC_offset;
  };

  explicit AD1CCty (DataDirectories const&);
  void reload (DataDirectories const&);
  ~AD1CCty ();
  Record lookup (QString const& call) const;
  QStringList abbreviated_names (EntityView view) const;
  bool is_primary_prefix (QString const& token, EntityView view = EntityView::WAE) const;
  bool is_known_prefix (QString const& token, EntityView view = EntityView::WAE) const;
  QString version () const;
  Q_SIGNAL void cty_loaded (QString const& version) const;

  QString findState (QString const& grid) const;   //NJ0A

private:
  class impl;
  pimpl<impl> m_;
};

#if !defined (QT_NO_DEBUG_STREAM)
QDebug operator << (QDebug, AD1CCty::Record const&);
#endif

#endif
