#include "IqHuntPanel.hpp"

#include "Audio/Q65Submode.hpp"

#include <algorithm>

#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using IqHuntRun::Mode;

namespace
{
  constexpr int max_rows = 500;
  constexpr int role_mode = Qt::UserRole + 1;
  constexpr int role_submode = Qt::UserRole + 2;
  constexpr int role_period = Qt::UserRole + 3;
  constexpr int role_freq = Qt::UserRole + 4;
  constexpr int role_table = Qt::UserRole + 5;
  constexpr int role_line = Qt::UserRole + 6;

  // Put the selected rows (or all of them) on the clipboard as tab separated
  // text, in the order shown
  void copy_rows (QTableWidget * table, bool all)
  {
    QStringList lines;
    for (int row = 0; row < table->rowCount (); ++row)
      {
        if (!all && !table->item (row, 0)->isSelected ()) continue;
        QStringList cells;
        for (int col = 0; col < table->columnCount (); ++col)
          if (!table->isColumnHidden (col))
            cells << (table->item (row, col) ? table->item (row, col)->text () : QString {});
        lines << cells.join (QLatin1Char {'\t'});
      }
    if (!lines.isEmpty ()) QGuiApplication::clipboard ()->setText (lines.join (QLatin1Char {'\n'}) + QLatin1Char {'\n'});
  }

  // the combo's index 0 is "None"
  Mode mode_of_index (int i) {return static_cast<Mode> (i - 1);}

  QString mode_name (Mode m)
  {
    switch (m)
      {
      case Mode::FT8: return "FT8";
      case Mode::FT4: return "FT4";
      case Mode::JT65: return "JT65";
      case Mode::Q65: return "Q65";
      case Mode::WSPR: return "WSPR";
      }
    return {};
  }
}

IqHuntPanel::IqHuntPanel (QSettings * settings, QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , budget_ {new QDoubleSpinBox {this}}
  , table_ {nullptr}
  , wspr_table_ {nullptr}
{
  // the window's background is dark and its widgets do not paint their own
  setStyleSheet ("QLabel {color: #d8d8d8;}");
  auto * top = new QVBoxLayout {this};
  top->setContentsMargins (6, 2, 6, 2);
  top->setSpacing (2);
  auto * grid = new QGridLayout;
  grid->setSpacing (4);
  grid->addWidget (new QLabel {tr ("Other modes:")}, 0, 1, 1, 2);
  QStringList const modes {tr ("None"), "FT8", "FT4", "JT65", "Q65", "WSPR"};
  for (int i = 0; i < slot_count; ++i)
    {
      Row& r = rows_[i];
      r.mode = new QComboBox {this};
      r.mode->addItems (modes);
      r.submode = new QComboBox {this};
      r.period = new QComboBox {this};
      for (int s : {15, 30, 60, 120, 300}) r.period->addItem (tr ("%1 s").arg (s), s);
      r.period->setCurrentIndex (2);
      r.channels = new QSpinBox {this};
      r.channels->setRange (1, 8);
      r.channels->setSuffix (tr (" ch"));
      r.channels->setToolTip (tr ("Channels of 3 kHz from the working frequency upward; one at the edge of the stream may be moved down"));
      r.status = new QLabel {this};
      grid->addWidget (r.mode, i + 1, 1);
      grid->addWidget (r.submode, i + 1, 2);
      grid->addWidget (r.period, i + 1, 3);
      grid->addWidget (r.channels, i + 1, 4);
      grid->addWidget (r.status, i + 1, 5);
      QString const key = QString {"IqHunt/Slot%1/"}.arg (i);
      if (settings_)
        {
          r.mode->setCurrentIndex (std::max (0, std::min (5, settings_->value (key + "Mode", 0).toInt ())));
          r.period->setCurrentIndex (std::max (0, std::min (4, settings_->value (key + "Period", 2).toInt ())));
          update_row (i);                    // the submodes offered depend on the period
          r.submode->setCurrentIndex (std::max (0, std::min (r.submode->count () - 1,
                                                             settings_->value (key + "Submode", 0).toInt ())));
          r.channels->setValue (settings_->value (key + "Channels", 1).toInt ());
        }
      else
        {
          update_row (i);
        }
      connect (r.mode, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this, i] (int) {
          update_row (i);
          Q_EMIT settingsChanged ();
        });
      connect (r.submode, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int) {Q_EMIT settingsChanged ();});
      connect (r.period, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this, i] (int) {
          update_row (i);
          Q_EMIT settingsChanged ();
        });
      connect (r.channels, QOverload<int>::of (&QSpinBox::valueChanged), this, [this] (int) {Q_EMIT settingsChanged ();});
    }
  budget_->setRange (15.0, 300.0);
  budget_->setDecimals (0);
  budget_->setSuffix (tr (" s late at most"));
  budget_->setValue (settings_ ? settings_->value ("IqHunt/Budget", 45.0).toDouble () : 45.0);
  budget_->setToolTip (tr ("A period still waiting this long after it ended is dropped"));
  grid->addWidget (budget_, 0, 3, 1, 2);
  connect (budget_, QOverload<double>::of (&QDoubleSpinBox::valueChanged), this, [this] (double) {Q_EMIT settingsChanged ();});
  auto * reset = new QPushButton {tr ("Reset counts"), this};
  reset->setToolTip (tr ("Set the dropped and failed counts of all rows back to zero"));
  connect (reset, &QPushButton::clicked, this, [this] {Q_EMIT resetCountsRequested ();});
  grid->addWidget (reset, 0, 5, Qt::AlignLeft);
  grid->setColumnStretch (5, 1);
  top->addLayout (grid);

  table_ = make_table (true);
  wspr_table_ = make_table (false);       // a WSPR spot is only listed: a double click does nothing
  wspr_table_->setColumnHidden (1, true);       // always WSPR
  auto * lists = new QHBoxLayout;
  lists->setSpacing (4);
  lists->addWidget (table_, 3);
  lists->addWidget (wspr_table_, 2);
  top->addLayout (lists, 1);
  show_wspr_table ();
}

QTableWidget * IqHuntPanel::make_table (bool activatable)
{
  auto * table = new QTableWidget {0, 6, this};
  table->setHorizontalHeaderLabels ({tr ("UTC"), tr ("Mode"), tr ("dB"), tr ("DT"), tr ("Frequency"), tr ("Message")});
  table->verticalHeader ()->hide ();
  table->setEditTriggers (QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior (QAbstractItemView::SelectRows);
  table->horizontalHeader ()->setStretchLastSection (true);
  table->setColumnWidth (0, 60);
  table->setColumnWidth (1, 56);
  table->setColumnWidth (2, 40);
  table->setColumnWidth (3, 48);
  table->setColumnWidth (4, 100);
  table->setContextMenuPolicy (Qt::CustomContextMenu);
  connect (table, &QWidget::customContextMenuRequested, this, [table] (QPoint const& pos) {
    QMenu menu;
    auto * copy = menu.addAction (tr ("Copy selected rows"));
    copy->setEnabled (!table->selectedItems ().isEmpty ());
    auto * copy_all = menu.addAction (tr ("Copy all rows"));
    copy_all->setEnabled (table->rowCount () > 0);
    auto const * chosen = menu.exec (table->viewport ()->mapToGlobal (pos));
    if (chosen == copy) copy_rows (table, false);
    else if (chosen == copy_all) copy_rows (table, true);
  });
  auto * copy_key = new QShortcut {QKeySequence::Copy, table};
  copy_key->setContext (Qt::WidgetShortcut);
  connect (copy_key, &QShortcut::activated, table, [table] {copy_rows (table, false);});
  if (activatable)
    connect (table, &QTableWidget::cellDoubleClicked, this, [this, table] (int row, int) {
      auto const * a = table->item (row, 0);
      if (!a) return;
      IqHuntRun::Slot what;
      what.mode = static_cast<Mode> (a->data (role_mode).toInt ());
      what.submode = static_cast<char> (a->data (role_submode).toInt ());
      what.period_s = a->data (role_period).toInt ();
      Q_EMIT resultActivated (what, a->data (role_freq).toDouble (), a->data (role_table).toDouble (),
                              a->data (role_line).toString ());
    });
  return table;
}

// The WSPR list is shown while a slot is set to WSPR
void IqHuntPanel::show_wspr_table ()
{
  bool wspr = false;
  for (auto const& r : rows_) wspr = wspr || mode_of_index (r.mode->currentIndex ()) == Mode::WSPR;
  wspr_table_->setVisible (wspr);
}

void IqHuntPanel::update_row (int index)
{
  Row& r = rows_[index];
  int const i = r.mode->currentIndex ();
  bool const none = i == 0;
  Mode const m = mode_of_index (i);
  int const chosen = r.submode->currentIndex ();
  r.submode->blockSignals (true);
  r.submode->clear ();
  int const letters = none ? 0 : m == Mode::JT65 ? 3
    : m == Mode::Q65 ? q65HighestSubmode (r.period->currentData ().toInt ()) + 1 : 0;
  for (int k = 0; k < letters; ++k) r.submode->addItem (QString (QChar {'A' + k}));
  if (letters > 0) r.submode->setCurrentIndex (std::max (0, std::min (letters - 1, chosen)));
  r.submode->blockSignals (false);
  r.submode->setVisible (letters > 0);
  r.period->setVisible (!none && m == Mode::Q65);
  r.channels->setVisible (!none && m != Mode::WSPR);
  r.status->setVisible (!none);
  if (none) r.status->clear ();
  if (wspr_table_) show_wspr_table ();
}

IqHuntPanel::SlotSetting IqHuntPanel::slot (int index) const
{
  SlotSetting s;
  Row const& r = rows_[index];
  int const i = r.mode->currentIndex ();
  if (i <= 0) return s;
  s.enabled = true;
  s.what.mode = mode_of_index (i);
  if (r.submode->count () > 0) s.what.submode = static_cast<char> ('A' + r.submode->currentIndex ());
  if (s.what.mode == Mode::Q65) s.what.period_s = r.period->currentData ().toInt ();
  s.channels = r.channels->value ();
  return s;
}

double IqHuntPanel::budgetSeconds () const {return budget_->value ();}

void IqHuntPanel::setStatus (int index, QString const& text)
{
  rows_[index].status->setText (text);
}

void IqHuntPanel::addResults (QList<IqHuntScheduler::Result> const& results)
{
  for (auto const& x : results)
    {
      QTableWidget * const table = x.mode == Mode::WSPR ? wspr_table_ : table_;
      table->insertRow (0);
      auto make = [] (QString const& t, bool right) {
          auto * it = new QTableWidgetItem {t};
          if (right) it->setTextAlignment (Qt::AlignRight | Qt::AlignVCenter);
          return it;
        };
      auto * first = make (x.utc, false);
      first->setData (role_mode, static_cast<int> (x.mode));
      first->setData (role_submode, static_cast<int> (x.what.submode));
      first->setData (role_period, x.what.period_s);
      first->setData (role_freq, x.frequency_hz);
      first->setData (role_table, x.table_hz);
      if (x.mode != Mode::WSPR) first->setData (role_line, IqHuntScheduler::decodeLine (x));
      table->setItem (0, 0, first);
      QString const name = x.mode == Mode::JT65 || x.mode == Mode::Q65
        ? mode_name (x.mode) + QString (QChar {x.what.submode}) : mode_name (x.mode);
      table->setItem (0, 1, make (name, false));
      table->setItem (0, 2, make (QString::number (x.snr), true));
      table->setItem (0, 3, make (QString::number (x.dt, 'f', 1), true));
      table->setItem (0, 4, make (QString::number (x.frequency_hz / 1e6, 'f', 6), true));
      table->setItem (0, 5, make (x.message, false));
    }
  // The oldest rows go from the bottom. When one of them is the current row (a clicked or copied
  // row has moved down with every result), the view would scroll to its neighbour at the bottom.
  for (QTableWidget * t : {table_, wspr_table_})
    {
      if (t->rowCount () <= max_rows) continue;
      auto * const bar = t->verticalScrollBar ();
      int const position = bar->value ();
      bool const auto_scroll = t->hasAutoScroll ();
      t->setAutoScroll (false);
      while (t->rowCount () > max_rows) t->removeRow (t->rowCount () - 1);
      t->setAutoScroll (auto_scroll);
      bar->setValue (position);
    }
}

void IqHuntPanel::clearResults ()
{
  table_->setRowCount (0);
  wspr_table_->setRowCount (0);
}

void IqHuntPanel::saveSettings ()
{
  if (!settings_) return;
  for (int i = 0; i < slot_count; ++i)
    {
      Row const& r = rows_[i];
      QString const key = QString {"IqHunt/Slot%1/"}.arg (i);
      settings_->setValue (key + "Mode", r.mode->currentIndex ());
      settings_->setValue (key + "Submode", std::max (0, r.submode->currentIndex ()));
      settings_->setValue (key + "Period", r.period->currentIndex ());
      settings_->setValue (key + "Channels", r.channels->value ());
    }
  settings_->setValue ("IqHunt/Budget", budget_->value ());
}
