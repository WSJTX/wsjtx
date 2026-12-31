#include "AlertSoundsDialog.hpp"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include "models/DecodeHighlightingModel.hpp"
#include "widgets/MessageBox.hpp"

AlertSoundsDialog::AlertSoundsDialog (AlertSoundSets const& library, int index, QWidget * parent, bool direct_apply)
  : QDialog {parent}
  , library_ {library}
  , direct_apply_ {direct_apply}
{
  setWindowTitle (tr ("Alert Sounds"));
  setObjectName ("alert_sounds_dialog");
  auto * layout = new QVBoxLayout {this};
  auto * top = new QHBoxLayout;
  layout->addLayout (top);
  auto * label = new QLabel {tr ("Sound &set"), this};
  top->addWidget (label);
  sets_ = new QComboBox {this};
  sets_->setObjectName ("sound_sets");
  sets_->setSizeAdjustPolicy (QComboBox::AdjustToMinimumContentsLengthWithIcon);
  sets_->setMinimumContentsLength (12);
  label->setBuddy (sets_);
  top->addWidget (sets_, 1);
  auto * add = new QPushButton {tr ("&New…"), this};
  top->addWidget (add);
  auto * options = new QPushButton {tr ("Set &Options"), this};
  top->addWidget (options);
  auto * menu = new QMenu {options};
  options->setMenu (menu);
  auto * duplicate = menu->addAction (tr ("Duplicate…"));
  rename_ = menu->addAction (tr ("Rename…"));
  remove_ = menu->addAction (tr ("Delete…"));

  hint_ = new QLabel {this};
  hint_->setWordWrap (true);
  layout->addWidget (hint_);
  table_ = new QTableWidget {0, 2, this};
  table_->setObjectName ("alert_sounds");
  table_->setAccessibleName (tr ("Alert sounds"));
  table_->setHorizontalHeaderLabels ({tr ("Alert"), tr ("Sound")});
  table_->verticalHeader ()->hide ();
  table_->horizontalHeader ()->setDefaultAlignment (Qt::AlignLeft | Qt::AlignVCenter);
  table_->horizontalHeader ()->setStretchLastSection (true);
  table_->setSelectionBehavior (QAbstractItemView::SelectRows);
  table_->setSelectionMode (QAbstractItemView::SingleSelection);
  table_->setEditTriggers (QAbstractItemView::NoEditTriggers);
  table_->setAlternatingRowColors (true);
  table_->setShowGrid (false);
  table_->setWordWrap (false);
  layout->addWidget (table_, 1);

  auto row = [this] (QString const& name, QString const& file) {
    int const i = table_->rowCount ();
    table_->insertRow (i);
    auto * item = new QTableWidgetItem {name};
    item->setData (Qt::UserRole, file);
    table_->setItem (i, 0, item);
    table_->setItem (i, 1, new QTableWidgetItem);
  };
  using Highlight = DecodeHighlightingModel::Highlight;
  auto highlight = [&row] (Highlight type, QString const& file) {
    row (DecodeHighlightingModel::highlight_name (type), file);
  };
  highlight (Highlight::MyCall, "MyCall.wav");
  row (tr ("DX Call"), "DXcall.wav");
  row (tr ("Wanted"), "Wanted.wav");
  highlight (Highlight::DXCC, "DXCC.wav");
  highlight (Highlight::DXCCBand, "DXCCOnBand.wav");
  highlight (Highlight::Grid, "Grid.wav");
  highlight (Highlight::GridBand, "GridOnBand.wav");
  highlight (Highlight::Continent, "Continent.wav");
  highlight (Highlight::ContinentBand, "ContinentOnBand.wav");
  highlight (Highlight::CQZone, "CQZone.wav");
  highlight (Highlight::CQZoneBand, "CQZoneOnBand.wav");
  highlight (Highlight::ITUZone, "ITUZone.wav");
  highlight (Highlight::ITUZoneBand, "ITUZoneOnBand.wav");
  highlight (Highlight::CQ, "CQ.wav");
  row (tr ("QSY message received"), "Message.wav");
  table_->setCurrentCell (0, 0);
  table_->resizeColumnToContents (0);
  table_->setColumnWidth (0, table_->columnWidth (0) + fontMetrics ().horizontalAdvance ('M'));
  table_->resizeRowsToContents ();

  auto * actions = new QHBoxLayout;
  layout->addLayout (actions);
  play_ = new QPushButton {tr ("&Preview"), this};
  play_->setObjectName ("preview_sound");
  play_->setToolTip (tr ("Play the selected alert on the chosen output, including unsaved changes."));
  actions->addWidget (play_);
  choose_file_ = new QPushButton {tr ("&Choose WAV…"), this};
  choose_file_->setObjectName ("choose_sound");
  choose_file_->setToolTip (tr ("Choose a mono or stereo 8-bit or 16-bit PCM WAV file up to 10 seconds and 8 MiB."));
  actions->addWidget (choose_file_);
  restore_ = new QPushButton {tr ("&Restore Original"), this};
  restore_->setObjectName ("restore_sound");
  actions->addWidget (restore_);
  actions->addStretch ();
  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this};
  layout->addWidget (buttons);
  connect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect (sets_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, &AlertSoundsDialog::refresh);
  connect (table_, &QTableWidget::currentCellChanged, this, &AlertSoundsDialog::update_actions);
  connect (table_, &QTableWidget::cellDoubleClicked, this, &AlertSoundsDialog::choose);
  connect (choose_file_, &QPushButton::clicked, this, &AlertSoundsDialog::choose);
  connect (play_, &QPushButton::clicked, this, [this] {
    Q_EMIT preview (library_.file (selection (), key ()));
  });
  connect (restore_, &QPushButton::clicked, this, [this] {
    library_.sets[selection ()].clips.remove (key ());
    refresh (selection ());
  });
  connect (add, &QPushButton::clicked, this, [this] {
    auto const name = request_name (tr ("New Sound Set"), library_.unique_name (tr ("Custom")));
    if (!name.isEmpty ()) refresh (library_.create (name));
  });
  connect (duplicate, &QAction::triggered, this, [this] {
    auto const name = request_name (tr ("Duplicate Sound Set"), library_.unique_name (sets_->currentText ()));
    if (!name.isEmpty ()) refresh (library_.create (name, selection ()));
  });
  connect (rename_, &QAction::triggered, this, [this] {
    auto const name = request_name (tr ("Rename Sound Set"), sets_->currentText (), selection ());
    if (name.isEmpty ()) return;
    library_.sets[selection ()].name = name;
    refresh (selection ());
  });
  connect (remove_, &QAction::triggered, this, [this] {
    if (MessageBox::warning_message (this, tr ("Delete sound set “%1”?").arg (sets_->currentText ()),
                                     tr ("This removes the set from all configurations. Original WAV files are kept."),
                                     {}, MessageBox::Yes | MessageBox::Cancel, MessageBox::Cancel) != MessageBox::Yes) return;
    int const base = library_.voice (selection ());
    library_.sets.removeAt (selection ());
    refresh (base);
  });
  refresh (index);
  resize (fontMetrics ().horizontalAdvance ('M') * 43, sizeHint ().height () + table_->rowHeight (0) * 7);
}

int AlertSoundsDialog::selection () const
{
  return sets_->currentIndex ();
}

QString AlertSoundsDialog::key () const
{
  auto const * item = table_->item (table_->currentRow (), 0);
  return item ? item->data (Qt::UserRole).toString () : QString {};
}

void AlertSoundsDialog::refresh (int index)
{
  if (index < 0 || index >= library_.sets.size ())
    {
      update_actions ();
      return;
    }
  QSignalBlocker block {sets_};
  if (sets_->count () != library_.sets.size () || sets_->itemText (index) != library_.sets.at (index).name)
    {
      sets_->clear ();
      for (auto const& set : library_.sets) sets_->addItem (set.name);
    }
  sets_->setCurrentIndex (index);
  bool const installed = library_.installed (index);
  rename_->setEnabled (!installed);
  remove_->setEnabled (!installed);
  auto const& set = library_.sets.at (index);
  bool has_draft = false;
  for (int i = 0; i < table_->rowCount (); ++i)
    {
      auto const file = table_->item (i, 0)->data (Qt::UserRole).toString ();
      auto const clip = set.clips.constFind (file);
      auto const path = library_.file (index, file);
      QString name = path == library_.file (0, file) ? library_.sets.first ().name
                                                    : library_.sets.at (library_.voice (index)).name;
      if (clip != set.clips.cend ())
        {
          name = QFileInfo {path}.fileName () == clip->file ? clip->name : tr ("%1 (missing)").arg (clip->name);
          if (clip->draft) has_draft = true;
        }
      auto * item = table_->item (i, 1);
      item->setText (name);
      item->setToolTip (name + "\n" + path);
    }
  if (has_draft)
    hint_->setText (direct_apply_
      ? tr ("Click Preview to hear the sound. Click OK here and Apply to save.")
      : tr ("Click Preview to hear the sound. Click OK here and in Settings to save."));
  else if (installed)
    hint_->setText (tr ("Select an alert and click Choose WAV… to make a personal copy of this set."));
  else
    hint_->setText (tr ("Select an alert to preview or change its sound."));
  update_actions ();
}

void AlertSoundsDialog::update_actions ()
{
  auto const file = key ();
  bool const selected = !file.isEmpty () && selection () >= 0;
  choose_file_->setEnabled (selected);
  restore_->setEnabled (selected && library_.sets.at (selection ()).clips.contains (file));
  play_->setEnabled (selected && QFileInfo {library_.file (selection (), file)}.isReadable ());
}

void AlertSoundsDialog::choose ()
{
  if (!choose_file_->isEnabled ()) return;
  auto const file = key ();
  auto const path = QFileDialog::getOpenFileName (this, tr ("Choose Alert Sound"), last_directory_,
                                                 tr ("WAV files (*.wav *.WAV)"));
  if (path.isEmpty ()) return;
  last_directory_ = QFileInfo {path}.absolutePath ();
  int index = selection ();
  auto const error = library_.assign (index, file, path);
  if (!error.isEmpty ()) MessageBox::warning_message (this, tr ("Cannot use this sound"), error);
  else refresh (index);
}

QString AlertSoundsDialog::request_name (QString const& title, QString const& proposed, int renaming)
{
  QString name = proposed;
  for (;;)
    {
      bool ok = false;
      name = QInputDialog::getText (this, title, tr ("Sound set name"), QLineEdit::Normal, name, &ok).trimmed ();
      if (!ok) return {};
      if (!name.isEmpty () && (library_.unique_name (name) == name
          || (renaming >= 0 && !library_.sets.at (renaming).name.compare (name, Qt::CaseInsensitive)))) return name;
      MessageBox::warning_message (this, tr ("Enter a unique sound set name."));
    }
}

#include "moc_AlertSoundsDialog.cpp"
