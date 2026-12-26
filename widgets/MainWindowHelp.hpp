// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef MAIN_WINDOW_HELP_HPP
#define MAIN_WINDOW_HELP_HPP

#include <QAction>
#include <QCheckBox>
#include <QCoreApplication>
#include <QPushButton>
#include <QStringList>
#include "SpecialOperatingActivity.hpp"

class MainWindowHelp
{
  Q_DECLARE_TR_FUNCTIONS (MainWindowHelp)

public:
  static void setViewHelp (QCheckBox * menus, QAction * swl)
  {
    menus->setAccessibleName (tr ("Menus"));
    menus->setAccessibleDescription (tr ("Show or hide the menu bar. Hiding it reduces spacing and keeps the operating controls visible."));
    menus->setToolTip (menus->accessibleDescription ());
    swl->setToolTip (tr ("Hide the lower operating controls for listening. Transmit remains available. The MSK144 SWL decoder setting is unchanged."));
  }

  template<typename UI>
  static void updateModeHelp (UI& ui, QString const& mode, SpecialOperatingActivity activity, bool superFox)
  {
    using Op = SpecialOperatingActivity;
    bool const hound = activity == Op::HOUND;
    bool const fox = activity == Op::FOX;
    auto const describe = [] (QPushButton * button, QString const& name, QString const& description)
      {
        if (button->accessibleName () != name) button->setAccessibleName (name);
        if (button->accessibleDescription () != description)
          {
            button->setAccessibleDescription (description);
            button->setToolTip (QStringLiteral ("<p>%1</p>").arg (description.toHtmlEscaped ()));
          }
      };

    auto const modeHelp = [&mode] (QString const& name)
      {
        return mode == name ? tr ("%1 is active. Selecting it again may retune to a working frequency.").arg (name)
                            : tr ("Switch to %1.").arg (name);
      };
    auto const mayRetune = tr ("The dial may retune to a working frequency.");

    QStringList houndHelp;
    if (hound)
      houndHelp << (superFox ? tr ("Hound is active for SuperFox.") : tr ("Hound is active."))
                << tr ("Return to ordinary FT8 without changing the dial frequency.");
    else
      {
        if (fox) houndHelp << (superFox ? tr ("SuperFox is active.") : tr ("Fox is active."));
        houndHelp << tr ("Enter FT8 Hound on the current dial frequency.");
      }
    if (mode == "FT8")
      houndHelp << (superFox ? tr ("Right-click to turn off SuperFox.") : tr ("Right-click to turn on SuperFox."));
    else
      houndHelp << (superFox ? tr ("Right-click to turn off SuperFox and switch to FT8 without retuning.")
                             : tr ("Right-click to turn on SuperFox and switch to FT8 without retuning."));
    describe (ui.houndButton, tr ("FT8 Hound mode"), houndHelp.join (' '));

    QStringList ft8Help;
    if (hound) ft8Help << tr ("Turn off Hound and return to ordinary FT8.") << mayRetune;
    else if (fox) ft8Help << tr ("Turn off Fox and return to ordinary FT8.") << mayRetune;
    else ft8Help << modeHelp ("FT8");
    ft8Help << (activity == Op::NONE ? tr ("Right-click to turn on the selected special activity if this mode supports it.")
                                     : tr ("Right-click to turn off the current special activity without retuning."));
    describe (ui.ft8Button, tr ("FT8 mode"), ft8Help.join (' '));
    describe (ui.ft4Button, tr ("FT4 mode"), modeHelp ("FT4"));
    describe (ui.msk144Button, tr ("MSK144 mode"),
              activity > Op::EU_VHF ? tr ("MSK144 is unavailable with the current special activity.") : modeHelp ("MSK144"));

    QStringList q65Help;
    if (activity == Op::Q65_PILEUP)
      q65Help << tr ("Leave Q65 Pileup.") << mayRetune
              << tr ("Your Tx 1 setting is restored unless your callsign requires Tx 1.");
    else
      {
        q65Help << modeHelp ("Q65");
#ifdef Q_OS_MACOS
        q65Help << tr ("Cmd+right-click to select Q65 Pileup.");
#else
        q65Help << tr ("Ctrl+right-click to select Q65 Pileup.");
#endif
      }
    describe (ui.q65Button, tr ("Q65 mode"), q65Help.join (' '));
    describe (ui.jt65Button, tr ("JT65 mode"), modeHelp ("JT65") + ' ' + tr ("Right-click to switch to JT9."));
    describe (ui.echoButton, tr ("Echo mode"), modeHelp ("Echo"));
  }
};

#endif
