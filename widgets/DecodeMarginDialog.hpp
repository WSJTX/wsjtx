// -*- Mode: C++ -*-
#ifndef WSJTX_WIDGETS_DECODE_MARGIN_DIALOG_HPP
#define WSJTX_WIDGETS_DECODE_MARGIN_DIALOG_HPP

#include <functional>
#include <utility>
#include <vector>

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>

#include "Decoder/DecodeMargin.hpp"

class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSettings;
class QSpinBox;
class QTreeWidget;
class MarginPlot;

//! Tools | Decoding margin: how much noise recordings can take and still
//! decode. See Decoder/DecodeMargin.hpp.
//!
//! The settings start from the main window's, but are the window's own:
//! nothing changed here goes back. Starting it switches Monitor and Tx off, and
//! it stops if either is switched on again.
class DecodeMarginDialog final
  : public QWidget
{
  Q_OBJECT

public:
  //! main_window gives the settings now in use there; busy says that WSJT-X is
  //! monitoring or transmitting, and quiet switches both off.
  using SettingsFunction = std::function<DecodeMargin::Settings ()>;
  using BusyFunction = std::function<bool ()>;
  using QuietFunction = std::function<void ()>;

  DecodeMarginDialog (QSettings *, SettingsFunction main_window, BusyFunction busy, QuietFunction quiet
                      , QWidget * parent = nullptr);
  ~DecodeMarginDialog ();

  void add_files (QStringList const&);
  void use_main_window ();
  void swap_stations ();
  void start ();
  void stop ();
  void clear_results ();       //!< the plot and answers; keeps recordings and settings
  bool running () const;
  DecodeMargin::Settings settings () const;

protected:
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;

private:
  std::vector<std::pair<char const *, QLineEdit *>> station_fields () const;
  QString label (QString const& path) const;   //!< the name, with its folder if two are alike
  void label_results (DecodeMargin::Result&) const;
  void limit_submodes ();
  void read_settings ();
  void write_settings ();
  void show_settings (DecodeMargin::Settings const&);
  void choose_files ();
  void remove_files ();
  void save_csv ();
  void next_batch ();
  void show_margin (DecodeMargin::Result const&);
  void advance (double fraction_of_file);
  void decode_file ();         //!< the current one, with trial_
  void ask_again (QString const& expected, QStringList const& found);
  void ask_station (QString const& message, QString const& sender);
  void update_controls ();

  QSettings * settings_;
  SettingsFunction main_window_;
  BusyFunction busy_;
  QuietFunction quiet_;
  QElapsedTimer since_start_;
  int steps_ {0};                               // finished for this recording
  int step_hits_ {-1};                          // percentage decoded at the last one
  DecodeMargin::Sweep * sweep_;
  QStringList files_;
  QString directory_;
  QStringList queue_;                           // the recordings of this run
  DecodeMargin::Settings run_;                  // as they were at Start
  DecodeMargin::Settings trial_;                // run_, or a correction not yet proved
  bool corrected_ {false};                      // trial_ differs from run_
  int run_number_ {0};                          // tells a stale timer or prompt
  QPointer<QDialog> prompt_;                    // a question that holds up the run
  QWidget * controls_;                          // the settings, locked during a run
  std::vector<DecodeMargin::Result> results_;
  int batch_ {-1};                              // index into queue_
  QString codec_;
  QString share_dir_;

  QTreeWidget * file_list_;
  QTreeWidget * level_list_;
  MarginPlot * plot_;
  QLineEdit * my_call_, * my_grid_, * dx_call_, * dx_grid_, * expect_;
  QComboBox * period_, * submode_, * depth_, * progress_;
  QSpinBox * rx_, * tol_, * drift_, * bandwidth_, * trials_;
  QDoubleSpinBox * step_, * start_db_;
  QPushButton * add_, * remove_, * start_, * save_, * clear_;
  QLabel * status_;
  QProgressBar * progress_bar_;
};

#endif
