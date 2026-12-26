// SPDX-License-Identifier: GPL-3.0-or-later
#include "CentralLayout.hpp"

#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>

#include "DecodePane.hpp"

CentralLayout::CentralLayout (QVBoxLayout& column, QSplitter& splitter,
                              DecodePane& left, DecodePane& right,
                              QWidget& options, QWidget& controls)
  : column_ {column}
  , splitter_ {splitter}
  , left_ {left}
  , right_ {right}
  , options_ {options}
  , controls_ {controls}
{
}

void CentralLayout::addUpdateBanner (QWidget * banner)
{
  if (!banner) return;
  banner->hide ();
  column_.insertWidget (0, banner);
}

void CentralLayout::setDecodePresentation (bool menus, int spacing)
{
  menus_ = menus;
  for (auto * pane : {&left_, &right_})
    {
      pane->setSpacing (spacing);
      pane->setHeadingsVisible (menus_);
    }
  updateTitles ();
}

void CentralLayout::setRightDecodeVisible (bool visible)
{
  right_.setVisible (visible);
  updateTitles ();
}

void CentralLayout::updateTitles ()
{
  bool const visible = menus_ && !right_.isHidden ();
  left_.setTitleVisible (visible);
  right_.setTitleVisible (visible);
}

void CentralLayout::setDecodeOptionsVisible (bool visible)
{
  options_.setVisible (visible);
}

void CentralLayout::setOperatingControlsVisible (bool visible)
{
  controls_.setVisible (visible);
}

void CentralLayout::saveSplitter (QSettings& common) const
{
  common.setValue ("SplitterState", splitter_.saveState ());
}

void CentralLayout::restoreSplitter (QSettings const& common)
{
  splitter_.restoreState (common.value ("SplitterState").toByteArray ());
}
