#ifndef HIDDEN_STATIONS_DIALOG_HPP_
#define HIDDEN_STATIONS_DIALOG_HPP_

#include <functional>

#include <QDialog>
#include <QList>

#include "DecodeRuleSettings.hpp"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

class HiddenStationsDialog final
  : public QDialog
{
  Q_OBJECT

public:
  explicit HiddenStationsDialog (QList<DecodeRules::HiddenStationEntry> const& entries,
                                 bool show_paused_migration_notice = false,
                                 bool direct_apply = false,
                                 QWidget * parent = nullptr,
                                 std::function<bool (QString const&)> is_known_prefix = {});

  QList<DecodeRules::HiddenStationEntry> entries () const { return entries_; }

private:
  bool eventFilter (QObject * watched, QEvent * event) override;
  void add_entry ();
  void toggle_portable ();
  void set_portable_mode (DecodeRules::HiddenStationEntry&, bool include_portable);
  void remove_selected ();
  void clear_all ();
  void rebuild_tree (QString const& select_call = {});
  void update_buttons ();
  void update_migration_banner ();
  void show_validation (QString const& message);

  QList<DecodeRules::HiddenStationEntry> entries_;
  bool show_paused_migration_notice_ {false};
  std::function<bool (QString const&)> is_known_prefix_;
  QLineEdit * call_edit_ {nullptr};
  QCheckBox * portable_check_ {nullptr};
  QPushButton * add_button_ {nullptr};
  QLabel * validation_label_ {nullptr};
  QLabel * migration_banner_ {nullptr};
  QTreeWidget * tree_ {nullptr};
  QPushButton * toggle_portable_button_ {nullptr};
  QPushButton * remove_button_ {nullptr};
  QPushButton * clear_all_button_ {nullptr};
};

#endif // HIDDEN_STATIONS_DIALOG_HPP_
