#ifndef MESSAGEFILTERVISIBILITY_HPP
#define MESSAGEFILTERVISIBILITY_HPP

#include <functional>

#include <QString>

#include "MessageFilterLogic.hpp"

class DecodedText;

namespace MessageFilterVisibility
{
  // MSK144 geography/worked-before hide step, run after the keyword step has
  // kept the decode. An empty resolver disables the corresponding hide filter.
  bool hidesByGeography (const DecodedText& decodedtext,
                         const MessageFilterLogic::FilterContext& ctx,
                         std::function<QString (QString const&)> const& countryName,
                         std::function<QString (QString const&)> const& continent,
                         std::function<bool (QString const&, QString const&)> const& workedBeforeOnBand,
                         QString * ruleKey = nullptr);
}

#endif // MESSAGEFILTERVISIBILITY_HPP
