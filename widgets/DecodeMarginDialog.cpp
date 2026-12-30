#include "DecodeMarginDialog.hpp"

#include <algorithm>

#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtMath>

#include "Audio/Q65Submode.hpp"
#include "SettingsGroup.hpp"

#include "moc_DecodeMarginDialog.cpp"

namespace
{
  enum FileColumn {FileName, Message, Snr, Bandwidth, FirstStep, Margin, Range, LastSent};


  QStringList sent_names () {return {"CQ / Tx6", "Tx1", "Tx2", "Tx3", "Tx4", "Tx5"};}

  // the curve of the n-th result; the recording's name is shown in the same colour
  QColor curve_colour (int n)
  {
    static QColor const colours[] {{0, 90, 200}, {200, 60, 0}, {20, 130, 20}, {140, 0, 170}, {150, 110, 0}, {0, 110, 140}};
    return colours[n % 6];
  }

  QString margin_text (DecodeMargin::Result const& r)
  {
    if (r.has_margin) return QObject::tr ("%1 dB").arg (r.margin, 0, 'f', 1);
    if (!r.levels.empty () && 2 * r.levels.front ().hits <= r.levels.front ().trials)
      return QObject::tr ("none");
    return QObject::tr ("not reached");
  }

  QString range_text (DecodeMargin::Result const& r)
  {
    return r.has_range ? QObject::tr ("%1 to %2").arg (r.low, 0, 'f', 1).arg (r.high, 0, 'f', 1) : QString {};
  }
}

//! Percentage decoded against added noise, for each recording: the steps as
//! dots, and the curve fitted to them, on which the margin lies.
class MarginPlot final
  : public QWidget
{
public:
  explicit MarginPlot (std::vector<DecodeMargin::Result> const * results, QWidget * parent = nullptr)
    : QWidget {parent}
    , results_ {results}
  {
    setMinimumSize (320, 150);
    setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
  }

protected:
  void paintEvent (QPaintEvent *) override
  {
    QPainter p {this};
    p.setRenderHint (QPainter::Antialiasing);
    p.fillRect (rect (), palette ().base ());
    auto const h = p.fontMetrics ().height ();
    QRectF const area (p.fontMetrics ().horizontalAdvance ("100%") + 10, h,
                       0, 0);
    auto const plot = area.adjusted (0, 0, width () - area.left () - 12, height () - 3 * h);
    // the axis runs from the first step measured to the last
    double first {100.}, last {0.};
    for (auto const& r : *results_)
      {
        for (auto const& l : r.levels)
          {
            first = qMin (first, l.db);
            last = qMax (last, l.db);
          }
      }
    first = qMin (first, last);
    double const span {qMax (1., last - first)};
    auto const x = [&] (double db) {return plot.left () + plot.width () * (db - first) / span;};
    auto const y = [&] (double fraction) {return plot.bottom () - plot.height () * fraction;};
    for (auto const fraction : {0., 0.5, 1.})
      {
        p.setPen (QPen {palette ().color (QPalette::Mid), 1, Qt::DashLine});
        p.drawLine (QPointF {plot.left (), y (fraction)}, QPointF {plot.right (), y (fraction)});
        p.setPen (palette ().color (QPalette::Text));
        p.drawText (QRectF {0, y (fraction) - h / 2., plot.left () - 6, double (h)}
                    , Qt::AlignRight | Qt::AlignVCenter, QString::number (100 * fraction) + '%');
      }
    double const tick = span <= 2 ? 0.2 : span <= 6 ? 0.5 : span <= 12 ? 1. : 2.;
    for (int n = qCeil (first / tick - 1e-6); n * tick <= first + span + 1e-6; ++n)
      {
        p.drawText (QRectF {x (n * tick) - 20, plot.bottom () + 2, 40, double (h)}, Qt::AlignCenter
                    , QString::number (n * tick));
      }
    p.drawText (QRectF {plot.left (), plot.bottom () + h, plot.width (), double (h)}, Qt::AlignCenter
                , QObject::tr ("Added noise (dB)"));
    int n {0};
    for (auto const& r : *results_)
      {
        auto const colour = curve_colour (n++);
        p.setPen (QPen {colour, 2});
        p.setBrush (colour);
        QPolygonF line;
        for (auto const& l : r.levels) line << QPointF {x (l.db), y (double (l.hits) / l.trials)};
        for (auto const& point : line) p.drawEllipse (point, 2.5, 2.5);
        p.setBrush (Qt::NoBrush);
        if (r.has_margin)
          {
            // only between the first and last steps measured
            auto const from = r.levels.front ().db;
            auto const to = r.levels.back ().db;
            QPolygonF curve;
            for (int i = 0; i <= 200; ++i)
              {
                auto const db = from + (to - from) * i / 200.;
                curve << QPointF {x (db), y (DecodeMargin::fitted (db, r.margin, r.width))};
              }
            p.drawPolyline (curve);
          }
        else
          {
            p.drawPolyline (line);    // nothing fitted yet
          }
        if (r.has_margin)
          {
            p.setPen (QPen {colour, 1, Qt::DashLine});
            p.drawLine (QPointF {x (r.margin), y (0.)}, QPointF {x (r.margin), y (0.5)});
          }
      }
  }

private:
  std::vector<DecodeMargin::Result> const * results_;
};

DecodeMarginDialog::DecodeMarginDialog (QSettings * settings, SettingsFunction main_window, BusyFunction busy
                                        , QuietFunction quiet, QWidget * parent)
  : QWidget {parent, Qt::Window}
  , settings_ {settings}
  , main_window_ {std::move (main_window)}
  , busy_ {std::move (busy)}
  , quiet_ {std::move (quiet)}
  , sweep_ {new DecodeMargin::Sweep {this}}
{
  setWindowTitle (tr ("Q65 decoding margin"));
  auto * layout = new QVBoxLayout {this};

  // the recordings and their answers
  file_list_ = new QTreeWidget;
  file_list_->setObjectName ("file_list");
  file_list_->setRootIsDecorated (false);
  file_list_->setSelectionMode (QAbstractItemView::ExtendedSelection);
  file_list_->setHeaderLabels ({tr ("Recording"), tr ("Message"), tr ("SNR"), tr ("Bandwidth"), tr ("First step"), tr ("Margin"), tr ("95% range"), tr ("Last sent")});
  file_list_->header ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  file_list_->setMinimumHeight (4 * (file_list_->fontMetrics ().height () + 6));
  add_ = new QPushButton {tr ("Add recordings ...")};
  remove_ = new QPushButton {tr ("Remove")};
  auto * file_buttons = new QHBoxLayout;
  file_buttons->addWidget (add_);
  file_buttons->addWidget (remove_);
  file_buttons->addStretch ();
  auto * top = new QWidget;
  auto * top_layout = new QVBoxLayout {top};
  top_layout->setContentsMargins (0, 0, 0, 0);
  top_layout->addLayout (file_buttons);
  top_layout->addWidget (file_list_);

  // settings
  auto const edit = [] (char const * name) {
    auto * e = new QLineEdit;
    e->setObjectName (name);
    return e;
  };
  auto const spin = [] (char const * name, int low, int high) {
    auto * s = new QSpinBox;
    s->setObjectName (name);
    s->setRange (low, high);
    return s;
  };
  auto * stations = new QGroupBox {tr ("Stations")};
  auto * station_form = new QFormLayout {stations};
  auto const station = [&] (QString const& label, QLineEdit * call, QLineEdit * grid) {
    call->setPlaceholderText (tr ("call"));
    grid->setPlaceholderText (tr ("grid"));
    grid->setMaximumWidth (grid->fontMetrics ().horizontalAdvance ("MM00mmMM"));
    auto * row = new QHBoxLayout;
    row->addWidget (call);
    row->addWidget (grid);
    station_form->addRow (label, row);
  };
  station (tr ("Recorded by"), my_call_ = edit ("my_call"), my_grid_ = edit ("my_grid"));
  station (tr ("Station received"), dx_call_ = edit ("dx_call"), dx_grid_ = edit ("dx_grid"));

  auto * decoder = new QGroupBox {tr ("Decoder")};
  auto * decoder_form = new QFormLayout {decoder};
  period_ = new QComboBox;
  period_->addItems ({"15", "30", "60", "120", "300"});
  submode_ = new QComboBox;
  period_->setObjectName ("period");
  submode_->setObjectName ("submode");
  connect (period_, &QComboBox::currentTextChanged, this, [this] () {limit_submodes ();});
  limit_submodes ();
  depth_ = new QComboBox;
  depth_->addItems ({tr ("Fast"), tr ("Normal"), tr ("Deep")});
  progress_ = new QComboBox;
  progress_->setObjectName ("last_sent");
  progress_->addItems (QStringList {tr ("Automatic")} + sent_names ());
  progress_->setToolTip (tr ("What the recording station had last sent, which sets the decoder's assumptions;"
                             " Automatic works it out from each message"));
  decoder_form->addRow (tr ("T/R period (s)"), period_);
  decoder_form->addRow (tr ("Submode"), submode_);
  decoder_form->addRow (tr ("Depth"), depth_);
  decoder_form->addRow (tr ("Rx frequency (Hz)"), rx_ = spin ("rx", 0, 5000));
  decoder_form->addRow (tr ("F Tol (Hz)"), tol_ = spin ("tol", 1, 2500));
  decoder_form->addRow (tr ("Max Drift"), drift_ = spin ("drift", 0, 50));
  drift_->setToolTip (tr ("Maximum drift rate in units of symbol rate per transmission."));
  decoder_form->addRow (tr ("Last message sent"), progress_);

  auto * test = new QGroupBox {tr ("Test")};
  auto * test_form = new QFormLayout {test};
  expect_ = edit ("expect");
  expect_->setPlaceholderText (tr ("found automatically"));
  test_form->addRow (tr ("Expected message"), expect_);
  bandwidth_ = spin ("bandwidth", 0, 6000);
  bandwidth_->setSpecialValueText (tr ("Automatic"));
  bandwidth_->setToolTip (tr ("Receiver bandwidth, measured from each recording unless you type a value"));
  test_form->addRow (tr ("Bandwidth (Hz)"), bandwidth_);
  test_form->addRow (tr ("Trials per step"), trials_ = spin ("trials", 1, 1000));
  step_ = new QDoubleSpinBox;
  step_->setRange (0.1, 2.);      // larger steps give a poor 95% range
  step_->setSingleStep (0.1);
  step_->setDecimals (1);
  step_->setSuffix (" dB");
  step_->setObjectName ("step");
  test_form->addRow (tr ("Step"), step_);
  start_db_ = new QDoubleSpinBox;
  start_db_->setObjectName ("start_db");
  start_db_->setRange (-1., 40.);
  start_db_->setDecimals (0);
  start_db_->setSuffix (" dB");
  start_db_->setSpecialValueText (tr ("Automatic"));
  start_db_->setValue (-1.);
  start_db_->setToolTip (tr ("Noise added at the first step; Automatic finds it for each recording"
                             " with a few quick trials"));
  test_form->addRow (tr ("First step"), start_db_);

  auto * from_main = new QPushButton {tr ("Use main window settings")};
  auto * swap = new QPushButton {tr ("Swap stations")};
  auto * settings_buttons = new QHBoxLayout;
  settings_buttons->addWidget (from_main);
  settings_buttons->addWidget (swap);
  auto * column = new QWidget;
  controls_ = column;
  controls_->setObjectName ("controls");
  auto * left = new QVBoxLayout {column};
  left->setContentsMargins (0, 0, 0, 0);
  left->addLayout (settings_buttons);
  left->addWidget (stations);
  left->addWidget (decoder);
  left->addWidget (test);
  left->addStretch ();
  // the settings scroll, so that the window fits a small screen
  auto * scroll = new QScrollArea;
  scroll->setFrameShape (QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
  scroll->setWidgetResizable (true);
  scroll->setWidget (column);
  scroll->setMinimumWidth (column->sizeHint ().width () + scroll->verticalScrollBar ()->sizeHint ().width ());

  // the sweep
  plot_ = new MarginPlot {&results_};
  level_list_ = new QTreeWidget;
  level_list_->setObjectName ("level_list");
  level_list_->setRootIsDecorated (false);
  level_list_->setHeaderLabels ({tr ("Recording"), tr ("Added dB"), tr ("Decodes"), tr ("Mean SNR")});
  level_list_->header ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  // settings at full height; the recordings and the sweep beside them
  auto * right = new QSplitter {Qt::Vertical};
  right->addWidget (top);
  right->addWidget (plot_);
  right->addWidget (level_list_);
  right->setStretchFactor (0, 2);
  right->setStretchFactor (1, 3);
  right->setStretchFactor (2, 2);

  auto * body = new QHBoxLayout;
  body->addWidget (scroll);
  body->addWidget (right, 1);
  layout->addLayout (body, 1);

  status_ = new QLabel;
  status_->setObjectName ("status");
  status_->setWordWrap (true);
  start_ = new QPushButton {tr ("Start")};
  start_->setObjectName ("start");
  save_ = new QPushButton {tr ("Save CSV ...")};
  progress_bar_ = new QProgressBar;
  progress_bar_->setObjectName ("progress");
  progress_bar_->setRange (0, 1000);
  progress_bar_->setValue (0);
  layout->addWidget (progress_bar_);
  clear_ = new QPushButton {tr ("Clear")};
  clear_->setObjectName ("clear");
  clear_->setToolTip (tr ("Remove the plot and results; keeps the recordings and settings"));
  auto * buttons = new QHBoxLayout;
  buttons->addWidget (status_, 1);
  buttons->addWidget (start_);
  buttons->addWidget (clear_);
  buttons->addWidget (save_);
  layout->addLayout (buttons);
  for (auto * b : findChildren<QPushButton *> ()) b->setAutoDefault (false);

  connect (add_, &QPushButton::clicked, this, &DecodeMarginDialog::choose_files);
  connect (remove_, &QPushButton::clicked, this, &DecodeMarginDialog::remove_files);
  connect (swap, &QPushButton::clicked, this, &DecodeMarginDialog::swap_stations);
  connect (from_main, &QPushButton::clicked, this, &DecodeMarginDialog::use_main_window);
  connect (save_, &QPushButton::clicked, this, &DecodeMarginDialog::save_csv);
  connect (clear_, &QPushButton::clicked, this, &DecodeMarginDialog::clear_results);
  connect (start_, &QPushButton::clicked, this, [this] () {running () ? stop () : start ();});

  connect (sweep_, &DecodeMargin::Sweep::started, this, [this] (DecodeMargin::Result const& r) {
    if (corrected_)
      {
        // the correction works: show it, and use it for the rest; a message
        // typed in the prompt was for that recording alone
        auto const expect = run_.expect;
        run_ = trial_;
        run_.expect = expect;
        corrected_ = false;
        submode_->setCurrentIndex (run_.submode);
        my_call_->setText (run_.my_call);
        my_grid_->setText (run_.my_grid);
        dx_call_->setText (run_.dx_call);
        dx_grid_->setText (run_.dx_grid);
        rx_->setValue (run_.rx);
        tol_->setValue (run_.tol);
      }
    results_.push_back (r);
    results_.back ().file = label (r.path);
    if (auto * item = file_list_->topLevelItem (files_.indexOf (r.path)))
      {
        item->setForeground (FileName, curve_colour (int (results_.size ()) - 1));
        item->setText (Message, r.expect);
        item->setText (Snr, QString::number (r.clean_snr));
        item->setText (Bandwidth, QString::number (r.bandwidth));
        item->setText (LastSent, sent_names ().value (r.progress));
      }
  });
  connect (sweep_, &DecodeMargin::Sweep::first_step, this, [this] (double db) {
    if (auto * item = file_list_->topLevelItem (files_.indexOf (results_.back ().path)))
      item->setText (FirstStep, tr ("+%1 dB").arg (db));
  });
  connect (sweep_, &DecodeMargin::Sweep::progress, this, [this] (double db, int done, int trials) {
    // how many steps a recording needs is only known at the end: guess from
    // how well the last one decoded
    int const more = step_hits_ < 0 || step_hits_ >= 100 ? 6 : 3;
    int const most = int (run_.max_db / run_.step) + 1;
    int const total = qMax (steps_ + 1, qMin (most, steps_ + more));
    advance ((steps_ + double (done) / trials) / total);
    status_->setText (tr ("%1 (%2 of %3): +%4 dB, trial %5 of %6")
                      .arg (QFileInfo {queue_[batch_]}.fileName ()).arg (batch_ + 1).arg (queue_.size ())
                      .arg (db).arg (done).arg (trials));
  });
  connect (sweep_, &DecodeMargin::Sweep::level_done, this, [this] (DecodeMargin::Level const& l) {
    ++steps_;
    step_hits_ = 100 * l.hits / l.trials;
    auto& r = results_.back ();
    auto const lower = [] (DecodeMargin::Level const& a, DecodeMargin::Level const& b) {return a.db < b.db;};
    r.levels.insert (std::upper_bound (r.levels.begin (), r.levels.end (), l, lower), l);
    auto * item = new QTreeWidgetItem {level_list_, {r.file, QString::number (l.db), tr ("%1/%2").arg (l.hits).arg (l.trials)
                                                     , l.hits ? QString::number (l.snr, 'f', 1) : QString {}}};
    level_list_->scrollToItem (item);
    plot_->update ();
  });
  connect (sweep_, &DecodeMargin::Sweep::finished, this, [this] (DecodeMargin::Result const& r) {
    results_.back () = r;
    results_.back ().file = label (r.path);
    show_margin (results_.back ());
    next_batch ();
  });
  connect (sweep_, &DecodeMargin::Sweep::failed, this, [this] (QString const& what) {
    if (batch_ >= 0 && batch_ < queue_.size ())
      {
        auto * item = file_list_->topLevelItem (files_.indexOf (queue_[batch_]));
        if (item) item->setText (Message, what);
      }
    next_batch ();
  });
  connect (sweep_, &DecodeMargin::Sweep::not_decoded, this, &DecodeMarginDialog::ask_again);
  connect (sweep_, &DecodeMargin::Sweep::other_sender, this, &DecodeMarginDialog::ask_station);

  auto * watch = new QTimer {this};
  connect (watch, &QTimer::timeout, this, &DecodeMarginDialog::update_controls);
  watch->start (250);

  auto const defaults = main_window_ ();
  codec_ = defaults.codec;
  share_dir_ = defaults.share_dir;
  show_settings (defaults);
  trials_->setValue (defaults.trials);
  step_->setValue (defaults.step);
  read_settings ();
  update_controls ();
}

DecodeMarginDialog::~DecodeMarginDialog ()
{
  write_settings ();
}

void DecodeMarginDialog::read_settings ()
{
  SettingsGroup group {settings_, "DecodeMargin"};
  if (!restoreGeometry (settings_->value ("Geometry").toByteArray ())) resize (1000, 760);
  // never taller or wider than the screen, allowing for the frame and title
  if (screen ()) resize (size ().boundedTo (screen ()->availableGeometry ().size () - QSize {16, 48}));
  directory_ = settings_->value ("Directory").toString ();
  trials_->setValue (settings_->value ("Trials", trials_->value ()).toInt ());
  step_->setValue (settings_->value ("Step", step_->value ()).toDouble ());
  for (auto const& field : station_fields ())
    field.second->setText (settings_->value (field.first, field.second->text ()).toString ());
  // the decoder's settings as last used, over those of the main window
  period_->setCurrentText (settings_->value ("Period", period_->currentText ()).toString ());
  submode_->setCurrentIndex (qBound (0, settings_->value ("Submode", submode_->currentIndex ()).toInt (), submode_->count () - 1));
  depth_->setCurrentIndex (qBound (0, settings_->value ("Depth", depth_->currentIndex ()).toInt (), depth_->count () - 1));
  rx_->setValue (settings_->value ("Rx", rx_->value ()).toInt ());
  tol_->setValue (settings_->value ("Tol", tol_->value ()).toInt ());
  drift_->setValue (settings_->value ("MaxDrift", drift_->value ()).toInt ());
  progress_->setCurrentIndex (qBound (0, settings_->value ("LastSent", progress_->currentIndex ()).toInt (), progress_->count () - 1));
}

std::vector<std::pair<char const *, QLineEdit *>> DecodeMarginDialog::station_fields () const
{
  return {{"MyCall", my_call_}, {"MyGrid", my_grid_}, {"DxCall", dx_call_}, {"DxGrid", dx_grid_}};
}

void DecodeMarginDialog::write_settings ()
{
  SettingsGroup group {settings_, "DecodeMargin"};
  settings_->setValue ("Geometry", saveGeometry ());
  settings_->setValue ("Directory", directory_);
  settings_->setValue ("Trials", trials_->value ());
  settings_->setValue ("Step", step_->value ());
  settings_->setValue ("Period", period_->currentText ());
  settings_->setValue ("Submode", submode_->currentIndex ());
  settings_->setValue ("Depth", depth_->currentIndex ());
  settings_->setValue ("Rx", rx_->value ());
  settings_->setValue ("Tol", tol_->value ());
  settings_->setValue ("MaxDrift", drift_->value ());
  settings_->setValue ("LastSent", progress_->currentIndex ());
  for (auto const& field : station_fields ()) settings_->setValue (field.first, field.second->text ());
}

void DecodeMarginDialog::show_settings (DecodeMargin::Settings const& s)
{
  period_->setCurrentText (QString::number (s.period));
  submode_->setCurrentIndex (qBound (0, s.submode, submode_->count () - 1));
  depth_->setCurrentIndex (qBound (0, s.depth - 1, 2));
  progress_->setCurrentIndex (qBound (-1, s.qso_progress, 5) + 1);
  rx_->setValue (s.rx);
  tol_->setValue (s.tol);
  drift_->setValue (s.max_drift);
  my_call_->setText (s.my_call);
  my_grid_->setText (s.my_grid);
  dx_call_->setText (s.dx_call);
  dx_grid_->setText (s.dx_grid);
  start_db_->setValue (s.start_db);
}

void DecodeMarginDialog::use_main_window ()
{
  auto const s = main_window_ ();
  show_settings (s);
  bandwidth_->setValue (0);
  start_db_->setValue (-1.);
  expect_->clear ();
}

void DecodeMarginDialog::swap_stations ()
{
  auto const call = my_call_->text ();
  auto const grid = my_grid_->text ();
  my_call_->setText (dx_call_->text ());
  my_grid_->setText (dx_grid_->text ());
  dx_call_->setText (call);
  dx_grid_->setText (grid);
}

DecodeMargin::Settings DecodeMarginDialog::settings () const
{
  DecodeMargin::Settings s;
  s.codec = codec_;
  s.share_dir = share_dir_;
  s.period = period_->currentText ().toInt ();
  s.submode = submode_->currentIndex ();
  s.depth = depth_->currentIndex () + 1;
  s.rx = rx_->value ();
  s.tol = tol_->value ();
  s.max_drift = drift_->value ();
  s.qso_progress = progress_->currentIndex () - 1;    // Automatic is first
  s.my_call = my_call_->text ();
  s.my_grid = my_grid_->text ();
  s.dx_call = dx_call_->text ();
  s.dx_grid = dx_grid_->text ();
  s.expect = expect_->text ();
  s.bandwidth = bandwidth_->value ();
  s.step = step_->value ();
  s.start_db = start_db_->value ();
  s.trials = trials_->value ();
  // leave something for the windows to stay responsive
  s.workers = qMax (1, QThread::idealThreadCount () - 2);
  return s;
}

void DecodeMarginDialog::limit_submodes ()
{
  auto const wanted = submode_->currentIndex ();
  auto const highest = q65HighestSubmode (period_->currentText ().toInt ());
  submode_->clear ();
  for (int n = 0; n <= highest; ++n) submode_->addItem (QString {QChar {'A' + n}});
  submode_->setCurrentIndex (qBound (0, wanted, highest));
}

QString DecodeMarginDialog::label (QString const& path) const
{
  QFileInfo const file {path};
  for (auto const& other : files_)
    {
      if (QFileInfo {other} != file
          && !QFileInfo {other}.fileName ().compare (file.fileName (), Qt::CaseInsensitive))
        return QString {"%1 (%2)"}.arg (file.fileName (), file.dir ().dirName ());
    }
  return file.fileName ();
}

void DecodeMarginDialog::add_files (QStringList const& paths)
{
  for (auto const& path : paths)
    {
      // two stations' recordings of one period may well have the same name
      auto const same = [&path] (QString const& f) {return QFileInfo {f} == QFileInfo {path};};
      if (std::any_of (files_.cbegin (), files_.cend (), same)) continue;
      files_ << path;
      auto * item = new QTreeWidgetItem {file_list_};
      item->setToolTip (FileName, QDir::toNativeSeparators (path));
    }
  for (int row = 0; row < files_.size (); ++row) file_list_->topLevelItem (row)->setText (FileName, label (files_[row]));
  update_controls ();
}

void DecodeMarginDialog::choose_files ()
{
  auto const paths = QFileDialog::getOpenFileNames (this, tr ("Recordings"), directory_, tr ("WAV files (*.wav)"));
  if (paths.isEmpty ()) return;
  directory_ = QFileInfo {paths.front ()}.absolutePath ();
  add_files (paths);
}

void DecodeMarginDialog::remove_files ()
{
  for (auto * item : file_list_->selectedItems ())
    {
      auto const row = file_list_->indexOfTopLevelItem (item);
      files_.removeAt (row);
      delete file_list_->takeTopLevelItem (row);
    }
  update_controls ();
}

bool DecodeMarginDialog::running () const
{
  return batch_ >= 0;
}

void DecodeMarginDialog::start ()
{
  if (running () || files_.isEmpty ()) return;
  if (busy_ ()) quiet_ ();
  since_start_.start ();
  run_ = settings ();
  queue_ = files_;
  ++run_number_;
  clear_results ();
  write_settings ();
  batch_ = -1;
  next_batch ();
}

void DecodeMarginDialog::clear_results ()
{
  if (running ()) return;
  results_.clear ();
  level_list_->clear ();
  plot_->update ();
  for (int row = 0; row < file_list_->topLevelItemCount (); ++row)
    {
      auto * item = file_list_->topLevelItem (row);
      for (int column = Message; column <= LastSent; ++column) item->setText (column, {});
      item->setData (FileName, Qt::ForegroundRole, {});
    }
  progress_bar_->setValue (0);
  status_->clear ();
  update_controls ();
}

void DecodeMarginDialog::next_batch ()
{
  ++batch_;
  if (batch_ >= queue_.size ())
    {
      batch_ = -1;
      progress_bar_->setValue (progress_bar_->maximum ());
      double sum {0.};
      int n {0};
      for (auto const& r : results_) if (r.has_margin) sum += r.margin, ++n;
      status_->setText (n > 1 ? tr ("Finished. Mean margin of %1: %2 dB").arg (n).arg (sum / n, 0, 'f', 1) : tr ("Finished."));
      update_controls ();
      return;
    }
  trial_ = run_;
  corrected_ = false;
  decode_file ();
}

void DecodeMarginDialog::decode_file ()
{
  steps_ = 0;
  step_hits_ = -1;
  advance (0.);
  status_->setText (tr ("Decoding %1 (%2 of %3) ...").arg (QFileInfo {queue_[batch_]}.fileName ())
                    .arg (batch_ + 1).arg (queue_.size ()));
  // start from the event loop: a failure must not call back into this function
  auto const batch = batch_;
  auto const run = run_number_;
  QTimer::singleShot (0, this, [this, batch, run] () {
    // the run may have been stopped meanwhile
    if (run == run_number_ && batch == batch_) sweep_->start (trial_, queue_[batch]);
  });
  update_controls ();   // last: this can stop the run
}

void DecodeMarginDialog::ask_again (QString const& expected, QStringList const& found)
{
  if (!running ()) return;
  auto const path = queue_[batch_];
  auto const name = label (path);

  auto * prompt = new QDialog {this};
  prompt_ = prompt;
  prompt->setObjectName ("prompt");
  prompt->setWindowTitle (tr ("Message not decoded"));
  prompt->setAttribute (Qt::WA_DeleteOnClose);
  auto * layout = new QVBoxLayout {prompt};
  auto const what = expected.isEmpty () ? tr ("%1 did not decode, even without added noise.").arg (name)
    : tr ("%1 did not decode \"%2\", even without added noise.").arg (name, expected);
  auto advice = tr ("Check the submode and Rx frequency.");
  auto const recorder = trial_.my_call.trimmed ().toUpper ();
  auto const sender = trial_.dx_call.trimmed ().toUpper ();
  if (!recorder.isEmpty () && !sender.isEmpty ())
    {
      // a wrong call can stop a weak message decoding, and can't be changed here
      advice += '\n' + tr ("The decoder was told that %1 recorded this and that %2 was being received.\n"
                           "If that is wrong, press Stop, correct the stations (or use Swap stations)\n"
                           "and start again.").arg (recorder, sender);
    }
  auto * text = new QLabel {what + '\n' + (found.isEmpty () ? QString {}
                              : tr ("It did decode: %1").arg (found.join (", ")) + '\n')
                            + advice};
  text->setTextFormat (Qt::PlainText);
  layout->addWidget (text);

  auto * form = new QFormLayout;
  auto * submode = new QComboBox;
  submode->setObjectName ("submode");
  for (int n = 0; n < submode_->count (); ++n) submode->addItem (submode_->itemText (n));
  submode->setCurrentIndex (trial_.submode);
  auto const spin = [] (char const * object, QSpinBox const * like, int value) {
    auto * s = new QSpinBox;
    s->setObjectName (object);
    s->setRange (like->minimum (), like->maximum ());
    s->setValue (value);
    return s;
  };
  auto * rx = spin ("rx", rx_, trial_.rx);
  auto * tol = spin ("tol", tol_, trial_.tol);
  auto * expect = new QLineEdit {trial_.expect};
  expect->setObjectName ("expect");
  expect->setPlaceholderText (tr ("found automatically"));
  form->addRow (tr ("Submode"), submode);
  form->addRow (tr ("Rx frequency (Hz)"), rx);
  form->addRow (tr ("F Tol (Hz)"), tol);
  form->addRow (tr ("Expected message"), expect);
  layout->addLayout (form);

  auto * buttons = new QDialogButtonBox;
  auto * again = buttons->addButton (tr ("Try again"), QDialogButtonBox::AcceptRole);
  auto * skip = buttons->addButton (tr ("Skip this file"), QDialogButtonBox::ActionRole);
  auto * end = buttons->addButton (tr ("Stop"), QDialogButtonBox::RejectRole);
  again->setObjectName ("again");
  skip->setObjectName ("skip");
  end->setObjectName ("end");
  again->setDefault (true);
  layout->addWidget (buttons);

  auto const note = [this, path] () {
    if (auto * item = file_list_->topLevelItem (files_.indexOf (path))) item->setText (Message, tr ("not decoded"));
  };
  connect (again, &QPushButton::clicked, prompt, [=] () {
    prompt_ = nullptr;
    prompt->done (QDialog::Accepted);    // close () would count as Stop
    trial_.submode = submode->currentIndex ();
    trial_.rx = rx->value ();
    trial_.tol = tol->value ();
    trial_.expect = expect->text ();
    corrected_ = true;
    decode_file ();
  });
  connect (skip, &QPushButton::clicked, prompt, [=] () {
    prompt_ = nullptr;
    prompt->done (QDialog::Accepted);    // close () would count as Stop
    note ();
    next_batch ();
  });
  connect (end, &QPushButton::clicked, prompt, &QDialog::reject);
  connect (prompt, &QDialog::rejected, this, [this, note] () {
    note ();
    stop ();
  });

  status_->setText (tr ("%1 did not decode: waiting for you.").arg (name));
  prompt->open ();
}

void DecodeMarginDialog::ask_station (QString const& message, QString const& sender)
{
  if (!running ()) return;
  auto const path = queue_[batch_];
  auto const name = label (path);
  auto const typed = trial_.dx_call.trimmed ().toUpper ();

  auto * prompt = new QDialog {this};
  prompt_ = prompt;
  prompt->setObjectName ("station_prompt");
  prompt->setWindowTitle (tr ("Check the callsigns"));
  prompt->setAttribute (Qt::WA_DeleteOnClose);
  auto * layout = new QVBoxLayout {prompt};
  auto * text = new QLabel {
    tr ("%1 decodes \"%2\", sent by %3.").arg (name, message, sender) + '\n'
    + (typed.isEmpty () ? tr ("\"Station received\" is empty.") : tr ("\"Station received\" is %1.").arg (typed)) + '\n'
    + tr ("The decoder expects the station entered there, so the margin may come out too low.")};
  text->setTextFormat (Qt::PlainText);
  layout->addWidget (text);

  auto * buttons = new QDialogButtonBox;
  auto * use = buttons->addButton (tr ("Use %1").arg (sender), QDialogButtonBox::AcceptRole);
  auto * keep = buttons->addButton (tr ("Keep as typed"), QDialogButtonBox::ActionRole);
  auto * end = buttons->addButton (tr ("Stop"), QDialogButtonBox::RejectRole);
  use->setObjectName ("use");
  keep->setObjectName ("keep");
  end->setObjectName ("end");
  use->setDefault (true);
  layout->addWidget (buttons);

  connect (use, &QPushButton::clicked, prompt, [=] () {
    prompt_ = nullptr;
    prompt->done (QDialog::Accepted);    // close () would count as Stop
    // the sender entered as the recording station means the two are swapped
    if (DecodeMargin::same_station (sender, trial_.my_call))
      {
        trial_.my_call = trial_.dx_call;
        trial_.my_grid = trial_.dx_grid;
        trial_.dx_grid.clear ();
      }
    else if (!DecodeMargin::same_station (sender, trial_.dx_call))
      {
        trial_.dx_grid.clear ();          // it was the other station's
      }
    trial_.dx_call = sender;
    auto const grid = DecodeMargin::grid_of (message);
    if (!grid.isEmpty ()) trial_.dx_grid = grid;
    corrected_ = true;
    decode_file ();
  });
  connect (keep, &QPushButton::clicked, prompt, [=] () {
    prompt_ = nullptr;
    prompt->done (QDialog::Accepted);    // close () would count as Stop
    // not asked again in this run
    run_.accepted << sender;
    trial_.accepted << sender;
    decode_file ();
  });
  connect (end, &QPushButton::clicked, prompt, &QDialog::reject);
  connect (prompt, &QDialog::rejected, this, [this] () {stop ();});

  status_->setText (tr ("%1: waiting for you.").arg (name));
  prompt->open ();
}

void DecodeMarginDialog::advance (double fraction)
{
  auto const value = int (progress_bar_->maximum () * (batch_ + fraction) / queue_.size ());
  progress_bar_->setValue (qMax (progress_bar_->value (), value));    // never backwards
}

void DecodeMarginDialog::stop ()
{
  if (!running ()) return;
  sweep_->stop ();
  batch_ = -1;
  ++run_number_;
  if (auto * prompt = prompt_.data ())
    {
      prompt_ = nullptr;
      prompt->disconnect (this);        // not another Stop
      prompt->close ();
    }
  status_->setText (tr ("Stopped."));
  // the steps already completed may be enough for an answer
  if (steps_)
    {
      auto& r = results_.back ();
      DecodeMargin::conclude (r);
      show_margin (r);
      if (r.has_margin) status_->setText (tr ("Stopped. Margin from the steps completed."));
    }
  update_controls ();
}

void DecodeMarginDialog::show_margin (DecodeMargin::Result const& r)
{
  if (auto * item = file_list_->topLevelItem (files_.indexOf (r.path)))
    {
      item->setText (Margin, margin_text (r));
      item->setText (Range, range_text (r));
    }
  plot_->update ();
}

void DecodeMarginDialog::update_controls ()
{
  if (running () && busy_ ())
    {
      // a transmission being halted can switch Monitor back on as it ends
      if (since_start_.elapsed () < 5000) quiet_ ();
      else
        {
          stop ();
          status_->setText (tr ("Stopped: Monitor or Tx was switched on."));
        }
    }
  auto const active = running ();
  start_->setText (active ? tr ("Stop") : tr ("Start"));
  start_->setEnabled (active || !files_.isEmpty ());
  start_->setToolTip (tr ("Switches Monitor and Tx off"));
  controls_->setEnabled (!active);
  add_->setEnabled (!active);
  remove_->setEnabled (!active && !files_.isEmpty ());
  save_->setEnabled (!active && !results_.empty ());
  // also after a failure, which leaves a message but no results
  clear_->setEnabled (!active && (!results_.empty () || !status_->text ().isEmpty ()));
}

void DecodeMarginDialog::save_csv ()
{
  auto const path = QFileDialog::getSaveFileName (this, tr ("Save results"), directory_, tr ("CSV files (*.csv)"));
  if (path.isEmpty ()) return;
  QString text {"file,message,added_dB,decodes,trials,mean_SNR,margin_dB,low95_dB,high95_dB,bandwidth_Hz,last_sent\n"};
  for (auto const& r : results_)
    {
      for (auto const& l : r.levels)
        {
          text += QString {"\"%1\",%2,%3,%4,%5,%6,%7,%8,%9,%10,%11\n"}
            .arg (r.file, r.expect, QString::number (l.db), QString::number (l.hits)
                  , QString::number (l.trials), l.hits ? QString::number (l.snr, 'f', 1) : QString {}
                  , r.has_margin ? QString::number (r.margin, 'f', 2) : QString {}
                  , r.has_range ? QString::number (r.low, 'f', 2) : QString {})
            .arg (r.has_range ? QString::number (r.high, 'f', 2) : QString {}, QString::number (r.bandwidth)
                  , sent_names ().value (r.progress));
        }
    }
  QSaveFile file {path};
  if (!file.open (QIODevice::WriteOnly) || file.write (text.toUtf8 ()) < 0 || !file.commit ())
    {
      status_->setText (tr ("Cannot write %1: %2").arg (path, file.errorString ()));
    }
}

void DecodeMarginDialog::closeEvent (QCloseEvent * event)
{
  stop ();
  write_settings ();
  QWidget::closeEvent (event);
}

void DecodeMarginDialog::keyPressEvent (QKeyEvent * event)
{
  if (Qt::Key_Escape == event->key ()) close ();
  else QWidget::keyPressEvent (event);
}
