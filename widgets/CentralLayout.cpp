// SPDX-License-Identifier: GPL-3.0-or-later
#include "CentralLayout.hpp"

#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>
#include <QtGlobal>

#include "DecodePane.hpp"

namespace
{
  QVBoxLayout& createColumn (QWidget& host)
  {
    Q_ASSERT (!host.layout ());
    return *new QVBoxLayout {&host};
  }
}

CentralLayout::CentralLayout (QWidget& host, DecodePane& left, DecodePane& right,
                              QWidget& options, QWidget& controls)
  : column_ {createColumn (host)}
  , splitter_ {*new QSplitter {Qt::Horizontal, &host}}
  , left_ {left}
  , right_ {right}
  , options_ {options}
  , controls_ {controls}
{
  column_.setObjectName ("verticalLayout_6");
  column_.setContentsMargins (-1, -1, -1, 4);
  column_.setSpacing (6);

  splitter_.setObjectName ("decodes_splitter");
  splitter_.addWidget (&left_);
  splitter_.addWidget (&right_);
  // Reparenting named panes changes QSplitter's default handle names; preserve the runtime name.
  splitter_.handle (0)->setObjectName ("qt_splithandle_");
  splitter_.handle (1)->setObjectName ("qt_splithandle_");

  column_.addWidget (&splitter_);
  column_.addWidget (&options_);
  column_.addWidget (&controls_);
  // Keep decodes first in QObject::children() order so accessibility traversal matches visual order.
  splitter_.lower ();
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
