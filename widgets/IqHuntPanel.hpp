// -*- Mode: C++ -*-
#ifndef IQ_HUNT_PANEL_HPP__
#define IQ_HUNT_PANEL_HPP__

#include <QList>
#include <QWidget>

#include "Audio/IqHuntRun.hpp"
#include "Audio/IqHuntScheduler.hpp"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSettings;
class QSpinBox;
class QTableWidget;

// The secondary-mode ("hunt") slots of the IQ Spectrum window: three rows
// choosing mode, submode, Q65 period and channel count, the lateness budget,
// and the lists of everything the slots decoded (WSPR in a list of its own).
class IqHuntPanel : public QWidget
{
  Q_OBJECT

public:
  static constexpr int slot_count = 3;

  struct SlotSetting
  {
    bool enabled {false};
    IqHuntRun::Slot what;
    int channels {1};
  };

  explicit IqHuntPanel (QSettings * settings, QWidget * parent = nullptr);

  SlotSetting slot (int index) const;
  double budgetSeconds () const;
  // The slot's status, in its row: where it listens, or why it cannot.
  void setStatus (int index, QString const& text);
  void addResults (QList<IqHuntScheduler::Result> const& results);
  void clearResults ();
  void saveSettings ();

  // A double click on a result row; frequency_hz is the radio
  // frequency of the signal, line its decode line.
  Q_SIGNAL void resultActivated (IqHuntRun::Slot what, double frequency_hz, double table_hz, QString const& line);
  Q_SIGNAL void settingsChanged ();
  // The Reset counts button: all rows' dropped-period counts go back to zero.
  Q_SIGNAL void resetCountsRequested ();

private:
  void update_row (int index);
  QTableWidget * make_table (bool activatable);
  void show_wspr_table ();

  QSettings * settings_;
  struct Row
  {
    QComboBox * mode;
    QComboBox * submode;
    QComboBox * period;
    QSpinBox * channels;
    QLabel * status;
  };
  Row rows_[slot_count];
  QDoubleSpinBox * budget_;
  QTableWidget * table_;          // FT8, FT4, JT65 and Q65 results
  QTableWidget * wspr_table_;     // WSPR results: a spot every 2 minutes would be pushed out of table_
};

#endif
