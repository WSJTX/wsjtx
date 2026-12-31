#include "HiddenStationsDialog.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Radio.hpp"
#include "widgets/MessageBox.hpp"
#include "widgets/Theme.hpp"

namespace
{
  QString match_mode_text (DecodeRules::HiddenStationEntry const& entry)
  {
    if (!entry.include_portable_) return HiddenStationsDialog::tr ("Exact callsign");
    auto const base = entry.portable_base_.isEmpty ()
      ? Radio::suggested_portable_base (entry.callsign_) : entry.portable_base_;
    return HiddenStationsDialog::tr ("All portable versions of %1").arg (base.isEmpty () ? entry.callsign_ : base);
  }
}

HiddenStationsDialog::HiddenStationsDialog (QList<DecodeRules::HiddenStationEntry> const& entries,
                                            bool show_paused_migration_notice,
                                            bool direct_apply,
                                            QWidget * parent,
                                            std::function<bool (QString const&)> is_known_prefix)
  : QDialog {parent}
  , entries_ {entries}
  , show_paused_migration_notice_ {show_paused_migration_notice}
  , is_known_prefix_ {std::move (is_known_prefix)}
{
  setWindowTitle (tr ("Hidden Stations"));
  setObjectName (QStringLiteral ("hidden_stations_dialog"));
  resize (600, 420);

  auto * layout = new QVBoxLayout {this};

  auto * add_row = new QHBoxLayout;
  auto * call_label = new QLabel {tr ("&Callsign:"), this};
  call_edit_ = new QLineEdit {this};
  call_edit_->setObjectName (QStringLiteral ("hidden_station_call_edit"));
  call_edit_->setPlaceholderText (tr ("e.g. W1AW or W1AW/4KY"));
  call_edit_->setAccessibleName (tr ("Callsign to hide"));
  call_edit_->installEventFilter (this);
  call_label->setBuddy (call_edit_);
  add_button_ = new QPushButton {tr ("&Add"), this};
  add_button_->setObjectName (QStringLiteral ("hidden_station_add_button"));
  add_row->addWidget (call_label);
  add_row->addWidget (call_edit_, 1);
  add_row->addWidget (add_button_);
  layout->addLayout (add_row);

  portable_check_ = new QCheckBox {
    tr ("Include &portable versions (e.g. PJ2/CALL and CALL/PJ2)"), this};
  portable_check_->setObjectName (QStringLiteral ("hidden_station_portable_check"));
  layout->addWidget (portable_check_);

  validation_label_ = new QLabel {this};
  validation_label_->setWordWrap (true);
  validation_label_->setVisible (false);
  Theme::setState (validation_label_, Theme::State::Warning);
  layout->addWidget (validation_label_);

  bool const has_paused = std::any_of (entries_.cbegin (), entries_.cend (),
                                       [] (auto const& e) { return !e.enabled_; });
  migration_banner_ = new QLabel {
    tr ("Unchecked stations were imported from your previous Ignore List while Hide was off. "
        "Check a station to hide, mute, and skip it."), this};
  migration_banner_->setObjectName (QStringLiteral ("hidden_stations_migration_banner"));
  migration_banner_->setWordWrap (true);
  migration_banner_->setMargin (6);
  Theme::setState (migration_banner_, Theme::State::Information);
  migration_banner_->setVisible (show_paused_migration_notice && has_paused);
  layout->addWidget (migration_banner_);

  tree_ = new QTreeWidget {this};
  tree_->setObjectName (QStringLiteral ("hidden_stations_tree"));
  tree_->setAccessibleName (tr ("Hidden stations list"));
  tree_->setColumnCount (4);
  tree_->setHeaderLabels ({tr ("Active"), tr ("Callsign"), tr ("Behavior"), tr ("Match")});
  tree_->setRootIsDecorated (false);
  tree_->setUniformRowHeights (true);
  tree_->setAlternatingRowColors (true);
  tree_->setSelectionMode (QAbstractItemView::ExtendedSelection);
  tree_->header ()->setStretchLastSection (true);
  tree_->header ()->setSectionResizeMode (0, QHeaderView::ResizeToContents);
  tree_->header ()->setSectionResizeMode (1, QHeaderView::ResizeToContents);
  tree_->header ()->setSectionResizeMode (2, QHeaderView::ResizeToContents);
  layout->addWidget (tree_, 1);

  auto * action_row = new QHBoxLayout;
  toggle_portable_button_ = new QPushButton {tr ("&Toggle Portable"), this};
  toggle_portable_button_->setObjectName (QStringLiteral ("hidden_station_toggle_portable_button"));
  remove_button_ = new QPushButton {tr ("&Remove"), this};
  remove_button_->setObjectName (QStringLiteral ("hidden_station_remove_button"));
  clear_all_button_ = new QPushButton {tr ("C&lear All…"), this};
  clear_all_button_->setObjectName (QStringLiteral ("hidden_station_clear_all_button"));
  action_row->addWidget (toggle_portable_button_);
  action_row->addWidget (remove_button_);
  action_row->addStretch (1);
  action_row->addWidget (clear_all_button_);
  layout->addLayout (action_row);

  bool const has_skip_only = std::any_of (entries_.cbegin (), entries_.cend (),
                                          [] (auto const& e) { return e.skip_only_; });
  auto note_text = tr ("Checked stations are hidden from display, muted, and skipped for automatic calling. "
                       "Decoding, ALL.TXT, logging, PSK Reporter, and UDP output are unaffected.");
  if (has_skip_only)
    {
      note_text += QLatin1Char {' '}
        + tr ("Imported skip-only stations stay visible; add the same callsign to hide it as well.");
    }
  auto * note = new QLabel {note_text, this};
  note->setWordWrap (true);
  layout->addWidget (note);

  auto * buttons = new QDialogButtonBox {
    direct_apply ? (QDialogButtonBox::Apply | QDialogButtonBox::Cancel)
                 : (QDialogButtonBox::Ok | QDialogButtonBox::Cancel), this};
  if (auto * apply = buttons->button (QDialogButtonBox::Apply))
    {
      apply->setDefault (true);
      connect (apply, &QPushButton::clicked, this, &QDialog::accept);
    }
  connect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget (buttons);

  connect (add_button_, &QPushButton::clicked, this, &HiddenStationsDialog::add_entry);
  connect (call_edit_, &QLineEdit::textChanged, this, [this] { show_validation ({}); });
  connect (toggle_portable_button_, &QPushButton::clicked, this, &HiddenStationsDialog::toggle_portable);
  connect (remove_button_, &QPushButton::clicked, this, &HiddenStationsDialog::remove_selected);
  connect (clear_all_button_, &QPushButton::clicked, this, &HiddenStationsDialog::clear_all);
  connect (tree_, &QTreeWidget::itemSelectionChanged, this, &HiddenStationsDialog::update_buttons);
  connect (tree_, &QTreeWidget::itemDoubleClicked, this, [this] (QTreeWidgetItem *, int column) {
    if (column == 3) toggle_portable ();
  });
  connect (tree_, &QTreeWidget::itemChanged, this, [this] (QTreeWidgetItem * item, int column) {
    if (!item || column != 0) return;
    int const idx = tree_->indexOfTopLevelItem (item);
    if (idx < 0 || idx >= entries_.size ()) return;
    entries_[idx].enabled_ = item->checkState (0) == Qt::Checked;
    update_migration_banner ();
  });

  rebuild_tree ();
}

bool HiddenStationsDialog::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == call_edit_ && event->type () == QEvent::KeyPress)
    {
      auto const key = static_cast<QKeyEvent const *> (event)->key ();
      if (key == Qt::Key_Return || key == Qt::Key_Enter)
        {
          add_entry ();
          return true;
        }
    }
  return QDialog::eventFilter (watched, event);
}

void HiddenStationsDialog::add_entry ()
{
  auto const normalized = Radio::normalize_callsign (call_edit_->text ());
  if (normalized.isEmpty ())
    {
      show_validation (tr ("Enter a callsign to hide."));
      return;
    }
  if (!DecodeRules::is_valid_hidden_station_callsign (normalized))
    {
      show_validation (tr ("\"%1\" is not a valid callsign.").arg (normalized));
      return;
    }
  bool const portable = portable_check_->isChecked ();
  auto existing = std::find_if (entries_.begin (), entries_.end (), [&normalized] (auto const& entry) {
    return entry.callsign_ == normalized;
  });
  if (existing != entries_.end ())
    {
      existing->enabled_ = true;
      existing->skip_only_ = false;
      if (portable && !existing->include_portable_) set_portable_mode (*existing, true);
    }
  else
    {
      if (entries_.size () >= DecodeRules::maximum_hidden_stations)
        {
          show_validation (tr ("Hidden Stations is limited to %1 entries.").arg (DecodeRules::maximum_hidden_stations));
          return;
        }
      DecodeRules::HiddenStationEntry entry {normalized};
      set_portable_mode (entry, portable);
      entries_.append (std::move (entry));
    }
  call_edit_->clear ();
  show_validation ({});
  rebuild_tree (normalized);
}

void HiddenStationsDialog::toggle_portable ()
{
  for (auto * item : tree_->selectedItems ())
    {
      int const idx = tree_->indexOfTopLevelItem (item);
      if (idx < 0 || idx >= entries_.size ()) continue;
      auto& entry = entries_[idx];
      set_portable_mode (entry, !entry.include_portable_);
      item->setText (3, match_mode_text (entry));
    }
}

void HiddenStationsDialog::set_portable_mode (DecodeRules::HiddenStationEntry& entry, bool include_portable)
{
  entry.include_portable_ = include_portable;
  auto const base = include_portable ? Radio::suggested_portable_base (entry.callsign_, is_known_prefix_) : QString {};
  entry.portable_base_ = base == entry.callsign_ ? QString {} : base;
}

void HiddenStationsDialog::remove_selected ()
{
  auto const selected = tree_->selectedItems ();
  if (selected.isEmpty ()) return;
  QList<int> rows;
  rows.reserve (selected.size ());
  for (auto * item : selected)
    {
      int const idx = tree_->indexOfTopLevelItem (item);
      if (idx >= 0 && idx < entries_.size ()) rows.append (idx);
    }
  std::sort (rows.begin (), rows.end (), std::greater<int> ());
  for (int const idx : rows) entries_.removeAt (idx);
  rebuild_tree ();
}

void HiddenStationsDialog::clear_all ()
{
  if (entries_.isEmpty ()) return;
  if (MessageBox::query_message (this, tr ("Clear Hidden Stations"),
                                 tr ("Remove all %1 hidden station entries?").arg (entries_.size ()))
      != MessageBox::Yes)
    return;
  entries_.clear ();
  rebuild_tree ();
}

void HiddenStationsDialog::rebuild_tree (QString const& select_call)
{
  QSignalBlocker const blocker {tree_};
  tree_->clear ();
  QTreeWidgetItem * to_select {nullptr};
  for (auto const& entry : entries_)
    {
      auto * item = new QTreeWidgetItem (tree_);
      item->setFlags (Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
      item->setCheckState (0, entry.enabled_ ? Qt::Checked : Qt::Unchecked);
      item->setText (1, entry.callsign_);
      item->setText (2, entry.skip_only_ ? tr ("Visible, skip auto-calling") : tr ("Hide, mute, and skip"));
      item->setText (3, match_mode_text (entry));
      if (!select_call.isEmpty () && entry.callsign_ == select_call) to_select = item;
    }
  if (to_select)
    {
      tree_->setCurrentItem (to_select);
      tree_->scrollToItem (to_select);
    }
  update_buttons ();
  update_migration_banner ();
}

void HiddenStationsDialog::update_buttons ()
{
  bool const has_selection = !tree_->selectedItems ().isEmpty ();
  toggle_portable_button_->setEnabled (has_selection);
  remove_button_->setEnabled (has_selection);
  clear_all_button_->setEnabled (!entries_.isEmpty ());
}

void HiddenStationsDialog::update_migration_banner ()
{
  if (!migration_banner_) return;
  bool const has_paused = std::any_of (entries_.cbegin (), entries_.cend (),
                                       [] (auto const& e) { return !e.enabled_; });
  migration_banner_->setVisible (show_paused_migration_notice_ && has_paused);
}

void HiddenStationsDialog::show_validation (QString const& message)
{
  validation_label_->setText (message);
  validation_label_->setVisible (!message.isEmpty ());
}

#include "moc_HiddenStationsDialog.cpp"
