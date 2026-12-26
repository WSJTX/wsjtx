// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CENTRAL_LAYOUT_HPP
#define CENTRAL_LAYOUT_HPP

class DecodePane;
class QSettings;
class QSplitter;
class QVBoxLayout;
class QWidget;

class CentralLayout
{
public:
  CentralLayout (QVBoxLayout&, QSplitter&, DecodePane& left, DecodePane& right,
                 QWidget& options, QWidget& controls);

  void addUpdateBanner (QWidget *);
  void setDecodePresentation (bool menus, int spacing);
  void setRightDecodeVisible (bool visible);
  void setDecodeOptionsVisible (bool);
  void setOperatingControlsVisible (bool);
  void saveSplitter (QSettings& common) const;
  void restoreSplitter (QSettings const& common);

private:
  void updateTitles ();

  QVBoxLayout& column_;
  QSplitter& splitter_;
  DecodePane& left_;
  DecodePane& right_;
  QWidget& options_;
  QWidget& controls_;
  bool menus_ {true};
};

#endif
