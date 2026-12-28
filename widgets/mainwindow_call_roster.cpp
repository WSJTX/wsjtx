// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <algorithm>

#include "CallRosterWidget.hpp"
#include "DecodeContextBuilder.hpp"
#include "DecodedMessageReaction.hpp"
#include "activeStations.h"
#include "models/CallRosterModel.hpp"
#include "ui_mainwindow.h"

namespace
{
  bool sameReception (DecodeOperatingContext const& lhs, DecodeOperatingContext const& rhs)
  {
    return lhs.mode == rhs.mode && lhs.specOp == rhs.specOp && lhs.superFox == rhs.superFox
      && lhs.periodFrequency == rhs.periodFrequency && lhs.band == rhs.band
      && lhs.trPeriod == rhs.trPeriod && lhs.submode == rhs.submode
      && lhs.receiveCall () == rhs.receiveCall () && lhs.myGrid == rhs.myGrid;
  }

  bool supportsRosterCalling (DecodeOperatingContext const& reception)
  {
    return (reception.mode == QLatin1String ("FT8") || reception.mode == QLatin1String ("FT4"))
      && reception.specOp != SpecialOperatingActivity::FOX;
  }

  bool isUsFamilyEntity (std::optional<AD1CCty::Record> const& entity)
  {
    if (!entity) return false;
    static QStringList const us_family_prefixes {
      "K", "KL", "KH6", "KH0", "KH2", "KH8", "KP2", "KP4", "KG4"};
    return us_family_prefixes.contains (entity->dxcc.primary_prefix);
  }
}

DecodeOperatingContext MainWindow::currentCallRosterReception () const
{
  DecodeOperatingContext reception;
  reception.mode = m_mode;
  reception.specOp = m_specOp;
  reception.superFox = m_config.superFox ();
  reception.periodFrequency = m_operatingFrequency.rx ();
  reception.band = nominalRxBand ();
  reception.trPeriod = m_TRperiod;
  reception.submode = m_nSubMode;
  reception.myCall = m_config.my_callsign ();
  reception.myGrid = m_config.my_grid ();
  return reception;
}

bool MainWindow::callRosterReceptionMatches (DecodeOperatingContext const& reception) const
{
  return !reception.diskData && sameReception (reception, currentCallRosterReception ());
}

void MainWindow::syncActiveStationsContext ()
{
  auto const reception = currentCallRosterReception ();
  m_callRosterModel->setUseMiles (m_config.miles ());
  if (!sameReception (reception, m_callRosterReception))
    {
      if (reception.receiveCall () != m_callRosterReception.receiveCall ())
        {
          m_callRosterModel->clearAll ();
          m_callRosterModel->setActiveContext (reception.band, reception.mode);
        }
      else if (reception.band != m_callRosterModel->activeBand ())
        {
          m_callRosterModel->setActiveContext (reception.band, reception.mode);
        }
      else
        {
          m_callRosterModel->clearStations ();
          m_callRosterModel->setActiveContext (reception.band, reception.mode);
        }
      m_callRosterReception = reception;
    }
  if (m_ActiveStationsWidget)
    {
      m_ActiveStationsWidget->setStationContext (reception.receiveCall (), reception.myGrid,
                                                 reception.band, reception.mode,
                                                 reception.specOp == SpecOp::ARRL_DIGI);
      updateCallRosterCallAvailability ();
    }
}

void MainWindow::updateCallRosterCallAvailability ()
{
  if (m_ActiveStationsWidget)
    {
      auto * roster = m_ActiveStationsWidget->callRoster ();
      roster->setCallEnabled (!m_diskData && supportsRosterCalling (currentCallRosterReception ()));
      roster->setQuickCallEnabled (m_config.quick_call ());
    }
}

void MainWindow::recordCallRosterDecode (DecodedText const& decoded, DecodedText const& policyDecode,
                                         DecodeClassification const& facts, DecodeOperatingContext const& reception,
                                         DecodeRules::EditorRuleEffects const& effects,
                                         LegacyDecodeHighlights const& legacy,
                                         DecodeOutputPlan::KeywordFilterDecision const& filter,
                                         bool filteredBeforeRules, RuleSampleEvidence const& evidence)
{
  auto const& fields = decoded.fields ();
  if (!decoded.hasValidHeader () || fields.hasMalformedCalls || fields.sender != facts.sender
      || !callRosterReceptionMatches (reception) || m_diskData
      || Radio::base_callsign (facts.sender) == Radio::base_callsign (reception.receiveCall ()))
    return;

  if (!sameReception (reception, m_callRosterReception)) syncActiveStationsContext ();
  CallRosterEntry entry;
  entry.call = fields.sender;
  entry.message = decoded.message ();
  entry.latestDecodeLine = decoded.string ();
  entry.policyDecodeLine = policyDecode.string ();
  entry.reception = reception;
  entry.filteredBeforeRules = filteredBeforeRules;
  entry.recentGrid = evidence.recent_grid;
  entry.recentGridProvenance = evidence.grid_provenance;
  entry.decodeId = ++m_nextCallRosterDecodeId;
  entry.snr = decoded.snr ();
  entry.audioFreq = decoded.frequencyOffset ();
  entry.dt = decoded.dt ();
  auto const now = QDateTime::currentMSecsSinceEpoch ();
  entry.lastHeardMs = reception.receptionEnd.isValid ()
    ? qMin (now, reception.receptionEnd.toMSecsSinceEpoch ()) : now;
  if (now - entry.lastHeardMs > qint64 {m_callRosterModel->maxAgeSeconds ()} * 1000) return;

  if (reception.trPeriod > 0.0)
    {
      auto const slot = qRound64 (decoded.timeInSeconds () / reception.trPeriod);
      entry.txEven = slot % 2 == 0;
    }

  entry.directedToMe = DecodeRules::addressed_to_operator (decoded, reception.receiveCall ());
  bool const directedFinal73 = DecodedMessageReaction::isFinal73ForOperator (decoded, reception.receiveCall ());
  bool const finishing = fields.exchange == QLatin1String ("RR73") || fields.exchange == QLatin1String ("73");
  entry.readyToCall = !directedFinal73 && (fields.cq || finishing || fields.destination == QLatin1String ("QRZ"));
  if (fields.cq)
    entry.calling = fields.destination.isEmpty () ? QStringLiteral ("CQ") : fields.destination;
  else if (entry.directedToMe && !fields.exchange.isEmpty ())
    entry.calling = QStringLiteral ("%1 %2").arg (fields.destination, fields.exchange);
  else if (finishing)
    entry.calling = fields.exchange;
  else
    entry.calling = fields.destination;

  auto const * previous = m_callRosterModel->entryForCall (entry.call);
  if (previous && (now < previous->lastHeardMs
                   || now - previous->lastHeardMs > qint64 {m_callRosterModel->maxAgeSeconds ()} * 1000))
    {
      previous = nullptr;
    }
  entry.grid = facts.grid.isEmpty () && previous ? previous->grid : facts.grid;
  if (!facts.grid.isEmpty ())
    {
      if (isUsFamilyEntity (facts.entity))
        {
          auto state = m_logBook.countries ()->findState (entry.grid);
          if (state != QLatin1String ("**")) entry.state = state;
        }
      auto const grid_center = entry.grid.left (4) + QStringLiteral ("mm");
      if (azimuth_and_km (grid_center, entry.azimuth, entry.distanceKm))
        entry.points = arrlDigiPoints (entry.distanceKm);
    }

  updateCallRosterEntry (entry, policyDecode, facts, effects, legacy, filter);
  m_callRosterModel->upsertDecode (entry, now);
}

void MainWindow::updateCallRosterEntry (CallRosterEntry& entry, DecodedText const& policyDecode,
                                        DecodeClassification const& facts,
                                        DecodeRules::EditorRuleEffects const& effects,
                                        LegacyDecodeHighlights const& legacy,
                                        DecodeOutputPlan::KeywordFilterDecision const& filter)
{
  if (facts.entity)
    {
      auto const view = m_config.include_WAE_entities () ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC;
      auto const& entity = *facts.entity;
      entry.dxccName = entity.display_name (view);
      entry.dxccPrefix = entity.identity (view).primary_prefix;
      entry.continent = QString::fromLatin1 (AD1CCty::continent (entity.continent));
      entry.cqZone = entity.CQ_zone;
      entry.ituZone = entity.ITU_zone;
    }
  if (facts.worked)
    {
      entry.workedCall = facts.worked->call;
      entry.workedDxcc = facts.worked->entity;
      entry.workedGrid = facts.worked->grid;
    }
  if (facts.workedOnBand)
    {
      auto on_band = *facts.workedOnBand;
      if (facts.entity && !entry.grid.isEmpty () && facts.grid != entry.grid)
        {
          m_logBook.match (entry.call, entry.reception.mode, entry.grid, *facts.entity, on_band.call, on_band.entity,
                           on_band.grid, on_band.continent, on_band.cqZone, on_band.ituZone, entry.reception.band);
        }
      entry.workedCallOnBand = on_band.call;
      entry.workedDxccOnBand = on_band.entity;
      entry.workedGridOnBand = on_band.grid;
    }
  bool const on_band_known = facts.workedOnBand && m_callRosterHistoryComplete;
  entry.workedDxccOnBandKnown = on_band_known && !entry.dxccPrefix.isEmpty ();
  entry.workedGridOnBandKnown = on_band_known && !entry.grid.isEmpty ();
  entry.wantedRuleNames = effects.wanted_rule_names;

  using Highlight = DecodeHighlightingModel::Highlight;
  auto types = facts.highlights;
  entry.lotwUser = std::find (types.cbegin (), types.cend (), Highlight::LotW) != types.cend ();
  if (!entry.readyToCall) types.erase (std::remove (types.begin (), types.end (), Highlight::CQ), types.end ());
  auto const& highlight_items = m_config.decode_highlighting ().items ();
  auto row = DecodeHighlightingModel::resolve_colors (highlight_items, types, {}, {});
  if (entry.directedToMe)
    row = DecodeHighlightingModel::resolve_colors (highlight_items, {Highlight::MyCall}, row);
  entry.highlightStyle = {};
  if (row.background_.isValid () || row.foreground_.isValid ()
      || effects.row_background.isValid () || effects.row_foreground.isValid ())
    entry.highlightStyle = DecodeHighlightingModel::compose_row_style (row, effects.row_background, effects.row_foreground);

  std::optional<Theme::Text> sender_role;
  for (auto const& [call, role] : legacy.worked)
    if (call == entry.call) sender_role = role;
  for (auto const& match : legacy.user.matches_)
    {
      if (match.color_ != HighlightingRules::Color::None
          && legacy.userMessage.mid (match.start_, match.length_) == entry.call)
        sender_role = match.color_ == HighlightingRules::Color::Orange ? Theme::Text::Match : Theme::Text::GridMatch;
    }
  if (ui->actionHighlight_Whitelist_entries->isChecked () && matchesHighlightWhitelist (entry.call))
    sender_role = Theme::Text::Whitelist;
  if (!entry.call.isEmpty () && isStationHidden (entry.call) && !isActiveQsoPartner (entry.call))
    sender_role = Theme::Text::Blocked;
  entry.senderHighlightStyle = {};
  if (sender_role || effects.sender_background.isValid () || effects.sender_foreground.isValid ())
    entry.senderHighlightStyle = Theme::TextStyle {{effects.sender_background, effects.sender_foreground}, sender_role};

  updateCallRosterVisibility (entry, policyDecode, filter, hideByDecodeRule (effects, entry.reception));
  // Keep directed final 73 callable: aggregated roster rows only keep the latest decode,
  // so operators have no earlier line to double-click if they want to call again.
  entry.callable = supportsRosterCalling (entry.reception)
    && (entry.reception.specOp != SpecOp::HOUND
        || (policyDecode.timeInSeconds () % 30 == 0
            && !DecodedMessageReaction::isOtherHoundReport (policyDecode.messageWords ())));
}

void MainWindow::refreshCallRosterPresentation ()
{
  m_callRosterModel->tick (QDateTime::currentMSecsSinceEpoch ());
  m_callRosterModel->refreshPresentation ([this] (CallRosterEntry& entry) {
    DecodedText const decoded {entry.policyDecodeLine};
    auto const& reception = entry.reception;
    auto const facts = classifyDecode (decoded, reception.mode, reception.band, m_logBook, &m_config.lotw_users ());
    RuleSampleEvidence evidence;
    evidence.recent_grid = entry.recentGrid;
    evidence.grid_provenance = entry.recentGridProvenance;
    auto const context = decodeRuleContext (decoded, &reception, &facts, &evidence);
    DecodeRules::EditorRuleEffects effects;
    if (auto const policy = m_config.decode_rule_policy ())
      effects = DecodeRules::editor_rule_effects (DecodeRules::evaluate_editor_rules (*policy, context, false));
    auto const filter = decodeFilterDecision (decoded, entry.filteredBeforeRules, &facts);
    updateCallRosterEntry (entry, decoded, facts, effects, evaluateLegacyDecodeHighlights (context), filter);
  });
}

void MainWindow::callFromRoster (QString const& call, quint64, Qt::KeyboardModifiers modifiers)
{
  auto rejected = [this] (QString const& reason) {
    if (m_ActiveStationsWidget) m_ActiveStationsWidget->callRoster ()->showCallStatus (reason);
  };
  if (m_diskData)
    {
      rejected (tr ("Calling is unavailable during WAV playback."));
      return;
    }
  auto const entry = m_callRosterModel->entryForCall (call);
  if (!entry || !entry->callable || !callRosterReceptionMatches (entry->reception))
    {
      rejected (tr ("That station is no longer available on the current band/mode."));
      return;
    }
  auto line = entry->latestDecodeLine;
  DecodedText const decoded {line};
  if (decoded.fields ().sender != entry->call)
    {
      rejected (tr ("That station is no longer available on the current band/mode."));
      return;
    }
  if (modifiers == Qt::AltModifier)
    {
      selectStationWithoutTx (entry->call, entry->grid, entry->reception.mode,
                              entry->audioFreq, entry->snr, decoded.timeInSeconds ());
      return;
    }
  // Aggregated roster rows only keep the latest decode; rewrite a directed final 73
  // into a fresh call so the operator can still start a new QSO from this row.
  if (DecodedMessageReaction::isFinal73ForOperator (decoded, entry->reception.receiveCall ())
      && decoded.payloadOffset () > 0)
    {
      auto const prefix = line.left (decoded.payloadOffset ());
      auto const withGrid = (!entry->grid.isEmpty () && !entry->call.contains (QLatin1Char ('/')))
        ? QStringLiteral ("%1CQ %2 %3").arg (prefix, entry->call, entry->grid.left (4))
        : QStringLiteral ("%1CQ %2").arg (prefix, entry->call);
      line = DecodedText {withGrid}.fields ().sender == entry->call
        ? withGrid : QStringLiteral ("%1CQ %2").arg (prefix, entry->call);
    }
  handleDecodeSelection (line, modifiers, DecodedMessageReaction::SelectionOrigin::ManualLeftPane, {});
}
