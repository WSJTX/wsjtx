// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DECODE_PANE_HPP
#define DECODE_PANE_HPP

#include <QWidget>

class DisplayText;
class QLabel;

class DecodePane final : public QWidget
{
  Q_OBJECT

public:
  enum class Role { BandActivity, RxFrequency };

  explicit DecodePane (QWidget * parent = nullptr);
  void setRole (Role);
  DisplayText * display () const { return display_; }
  void setTitle (QString const&);
  void setHeadings (QString const&);
  void setContentFont (QFont const&);
  void setTitleVisible (bool);
  void setHeadingsVisible (bool);
  void setSpacing (int);
  void updateAccessibility ();
  void restoreHorizontalScroll ();

private:
  QLabel * const title_;
  QLabel * const headings_;
  DisplayText * const display_;
  int horizontalPosition_ {0};
};

#endif
