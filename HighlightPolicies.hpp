#ifndef HIGHLIGHT_POLICIES_HPP_
#define HIGHLIGHT_POLICIES_HPP_

#include "DecodeRules.hpp"

namespace HighlightPolicies
{
  // Inputs for the built-in worked-before/today/ignored/territory call
  // highlighting. Empty territory entries are ignored.
  struct WorkedStatusOptions final
  {
    bool worked_before_ {false};
    bool worked_today_ {false};
    bool ignored_ {false};
    bool bypass_ {false};
    QString territory1_;
    QString territory2_;
    QString territory3_;
    QString territory4_;
  };

  struct WorkedStatusMatch final
  {
    QString callsign_;
    DecodeRules::Field field_;
  };

  class WorkedStatusHighlighter final
  {
  public:
    QList<WorkedStatusMatch> evaluate (WorkedStatusOptions const&, DecodeRules::DecodeContext const&);

  private:
    DecodeRules::RuleDefinitions definitions_;
    DecodeRules::RuleSet matcher_;
  };
}

#endif
