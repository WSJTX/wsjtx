// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DECODE_CLASSIFICATION_HPP
#define DECODE_CLASSIFICATION_HPP

#include <optional>

#include "Decoder/decodedtext.h"
#include "Network/LotWUsers.hpp"
#include "Radio.hpp"
#include "logbook/logbook.h"
#include "models/DecodeHighlightingModel.hpp"

struct DecodeClassification
{
  struct WorkedBefore
  {
    bool call;
    bool entity;
    bool grid;
    bool continent;
    bool cqZone;
    bool ituZone;
  };

  QString sender;
  QString grid;
  std::optional<AD1CCty::Record> entity;
  std::optional<WorkedBefore> worked;
  std::optional<WorkedBefore> workedOnBand;
  DecodeHighlightingModel::HighlightTypes highlights;

  void addHighlights (bool lotw)
  {
    using Highlight = DecodeHighlightingModel::Highlight;
    auto add = [&] (bool wasWorked, Highlight type) {
      if (!wasWorked) highlights.push_back (type);
    };
    if (worked)
      {
        add (worked->entity, Highlight::DXCC);
        add (worked->grid, Highlight::Grid);
        add (worked->call, Highlight::Call);
        add (worked->continent, Highlight::Continent);
        add (worked->cqZone, Highlight::CQZone);
        add (worked->ituZone, Highlight::ITUZone);
      }
    if (workedOnBand)
      {
        add (workedOnBand->entity, Highlight::DXCCBand);
        add (workedOnBand->grid, Highlight::GridBand);
        add (workedOnBand->call, Highlight::CallBand);
        add (workedOnBand->continent, Highlight::ContinentBand);
        add (workedOnBand->cqZone, Highlight::CQZoneBand);
        add (workedOnBand->ituZone, Highlight::ITUZoneBand);
      }
    if (lotw) highlights.push_back (Highlight::LotW);
    highlights.push_back (Highlight::CQ);
  }
};

inline DecodeClassification classifyDecode (DecodedText const& decoded, QString const& mode,
                                             QString const& band, LogBook const& logbook,
                                             LotWUsers const * lotw = nullptr)
{
  DecodeClassification result;
  result.sender = decoded.fields().sender;
  result.grid = decoded.fields().grid;
  if (decoded.fields().hasMalformedCalls || !Radio::is_callsign (result.sender))
    {
      result.sender.clear ();
      result.grid.clear ();
      return result;
    }
  if (!result.grid.contains (Radio::decoded_grid_pattern ())) result.grid.clear ();
  result.entity = logbook.countries ()->lookup (result.sender);
  auto match = [&] (QString const& onBand) {
    DecodeClassification::WorkedBefore facts;
    logbook.match (result.sender, mode, result.grid, *result.entity,
                    facts.call, facts.entity, facts.grid, facts.continent,
                    facts.cqZone, facts.ituZone, onBand);
    if (result.grid.isEmpty ()) facts.grid = true;
    return facts;
  };
  result.worked = match ({});
  if (!band.isEmpty ()) result.workedOnBand = match (band);
  result.addHighlights (lotw && lotw->user (result.sender));
  return result;
}

#endif
