// SPDX-License-Identifier: GPL-3.0-or-later
#include "CallRosterWidget.hpp"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QEvent>
#include <QFontDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <utility>

#include "SettingsGroup.hpp"
#include "Theme.hpp"
#include "qt_helpers.hpp"

namespace
{
  constexpr auto columnLayoutGroup = "ColumnLayout";

  Qt::KeyboardModifiers callModifiers (Qt::KeyboardModifiers raw)
  {
    return raw & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
  }

  int elasticWeight (CallRosterModel::Column col)
  {
    switch (col)
      {
      case CallRosterModel::Dxcc: return 55;
      case CallRosterModel::Status: return 45;
      case CallRosterModel::Message: return 80;
      default: return 0;
      }
  }

  int columnMetricWidth (CallRosterModel::Column col, QFont const& tableFont, QFont const& headerFont,
                         bool includeSortIndicator, bool minimum)
  {
    QFont boldFont = tableFont;
    boldFont.setBold (true);
    QFontMetrics const fm {tableFont};
    QFontMetrics const bfm {boldFont};
    QFontMetrics const hfm {headerFont};

    constexpr int kCellPad = 14;
    constexpr int kHeaderPad = 16;
    constexpr int kSortIndicatorPad = 16;

    auto const dataW = [&] (QString const& sample, bool bold) {
      return (bold ? bfm : fm).horizontalAdvance (sample) + kCellPad;
    };
    int const headerW = hfm.horizontalAdvance (CallRosterModel::columnTitle (col))
                        + kHeaderPad + (includeSortIndicator ? kSortIndicatorPad : 0);

    int contentW = 48;
    switch (col)
      {
      case CallRosterModel::Call: contentW = dataW (QStringLiteral ("W1AW/P0"), true); break;
      case CallRosterModel::Calling: contentW = dataW (QStringLiteral ("W1AW -12"), true); break;
      case CallRosterModel::Snr: contentW = dataW (QStringLiteral ("-24"), true); break;
      case CallRosterModel::Spot: contentW = dataW (QStringLiteral ("-18/29m"), true); break;
      case CallRosterModel::Freq: contentW = dataW (QStringLiteral ("2950"), false); break;
      case CallRosterModel::Grid: contentW = dataW (QStringLiteral ("*KM25"), true); break;
      case CallRosterModel::Dxcc:
        contentW = dataW (minimum ? QStringLiteral ("*Germany") : QStringLiteral ("*United States"), true);
        break;
      case CallRosterModel::Age: contentW = dataW (QStringLiteral ("9m59s"), false); break;
      case CallRosterModel::CqZone: contentW = dataW (QStringLiteral ("40"), false); break;
      case CallRosterModel::ItuZone: contentW = dataW (QStringLiteral ("90"), false); break;
      case CallRosterModel::Continent: contentW = dataW (QStringLiteral ("NA"), false); break;
      case CallRosterModel::State: contentW = dataW (QStringLiteral ("WA"), false); break;
      case CallRosterModel::Azimuth: contentW = dataW (QStringLiteral ("360°"), false); break;
      case CallRosterModel::Distance: contentW = dataW (QStringLiteral ("19999 km"), false); break;
      case CallRosterModel::TxSlot:
        contentW = qMax (dataW (CallRosterModel::txSlotText (true), false),
                         dataW (CallRosterModel::txSlotText (false), false));
        break;
      case CallRosterModel::Status:
        contentW = dataW (minimum ? QStringLiteral ("*POTA") : QStringLiteral ("*Island LoTW"), true);
        break;
      case CallRosterModel::Points: contentW = dataW (QStringLiteral ("99"), false); break;
      case CallRosterModel::Message:
        contentW = dataW (minimum ? QStringLiteral ("CQ W1AW FN31") : QStringLiteral ("W1AW JA1XYZ -12"), false);
        break;
      case CallRosterModel::ColumnCount: break;
      }
    return qMax (contentW, headerW);
  }
}

CallRosterWidget::CallRosterWidget (QSettings * settings, QFont const& defaultFont,
                                    QWidget * parent, CallRosterModel * model)
  : QWidget {parent}
  , settings_ {settings}
  , defaultFont_ {defaultFont}
  , model_ {model ? model : new CallRosterModel {this}}
{
  proxy_.setSourceModel (model_);

  // Prevent the view from selecting a neighboring station when a live row disappears.
  connect (&proxy_, &QAbstractItemModel::rowsAboutToBeRemoved, this,
           [this] (QModelIndex const& parent, int first, int last) {
             if (parent.isValid () || !table_ || !table_->selectionModel ()) return;
             auto const selected = table_->selectionModel ()->selectedRows (CallRosterModel::Call);
             if (!selected.isEmpty () && first <= selected.constFirst ().row () && selected.constFirst ().row () <= last)
               table_->selectionModel ()->clear ();
           });
  buildUi ();
  loadSettings ();
  applyEffectiveFont ();
  refreshThemeColors ();
  updateStatusStrip ();
  updateCallAction ();

  connect (model_, &QAbstractItemModel::rowsInserted, this, &CallRosterWidget::updateStatusStrip);
  connect (model_, &QAbstractItemModel::rowsRemoved, this, &CallRosterWidget::updateStatusStrip);
  connect (model_, &QAbstractItemModel::modelReset, this, &CallRosterWidget::updateStatusStrip);
  connect (&proxy_, &QAbstractItemModel::rowsInserted, this, &CallRosterWidget::updateStatusStrip);
  connect (&proxy_, &QAbstractItemModel::rowsRemoved, this, &CallRosterWidget::updateStatusStrip);
  connect (&proxy_, &QAbstractItemModel::modelReset, this, &CallRosterWidget::updateStatusStrip);
  connect (&proxy_, &QAbstractItemModel::layoutChanged, this, &CallRosterWidget::updateStatusStrip);
  connect (&proxy_, &QAbstractItemModel::dataChanged, this,
           [this] (QModelIndex const&, QModelIndex const&, QVector<int> const& roles) {
             if (roles.isEmpty () || roles.contains (CallRosterModel::CallableRole)) updateCallAction ();
           });
  connect (&proxy_, &QAbstractItemModel::modelReset, this, &CallRosterWidget::updateCallAction);
  connect (table_->selectionModel (), &QItemSelectionModel::selectionChanged,
           this, &CallRosterWidget::updateCallAction);
  connect (table_->horizontalHeader (), &QHeaderView::sectionResized, this,
           [this] (int, int oldWidth, int newWidth) {
             // Qt reports hiding or showing a column as a resize to or from zero.
             if (!adjustingColumns_ && isVisible () && oldWidth > 0 && newWidth > 0)
               userResizedColumns_ = true;
           });
  connect (table_->horizontalHeader (), &QHeaderView::sortIndicatorChanged, this,
           [this] (int, Qt::SortOrder) { fitElasticColumns (); });

  tickTimer_.setInterval (1000);
  connect (&tickTimer_, &QTimer::timeout, this, [this] {
      tickNow (QDateTime::currentMSecsSinceEpoch ());
    });
  callStatusTimer_.setSingleShot (true);
  callStatusTimer_.setInterval (4500);
  connect (&callStatusTimer_, &QTimer::timeout, this, [this] {
      callStatusLabel_->clear ();
      callStatusLabel_->hide ();
    });
}

CallRosterWidget::~CallRosterWidget ()
{
  tickTimer_.stop ();
  saveSettings ();
  if (table_)
    {
      table_->horizontalHeader ()->disconnect (this);
      table_->setModel (nullptr);
    }
}

void CallRosterWidget::buildUi ()
{
  auto * root = new QVBoxLayout {this};
  root->setContentsMargins (0, 0, 0, 0);
  root->setSpacing (0);

  // Optional collapsible quick-filter bar (hidden by default to maximize table area)
  filterBar_ = new QWidget {this};
  filterBar_->setObjectName (QStringLiteral ("callRosterFilterBar"));
  auto * barLayout = new QHBoxLayout {filterBar_};
  barLayout->setContentsMargins (6, 3, 6, 3);
  barLayout->setSpacing (8);

  cbReadyOnly_ = new QCheckBox {tr ("CQ/Ready"), filterBar_};
  cbReadyOnly_->setObjectName (QStringLiteral ("callRosterReadyOnly"));
  cbReadyOnly_->setToolTip (tr ("Show only stations calling CQ, finishing a QSO (RR73/73), or calling you."));
  barLayout->addWidget (cbReadyOnly_);

  cbHideWorked_ = new QCheckBox {tr ("Hide B4"), filterBar_};
  cbHideWorked_->setObjectName (QStringLiteral ("callRosterHideWorked"));
  cbHideWorked_->setToolTip (tr ("Hide stations already worked on the current band."));
  barLayout->addWidget (cbHideWorked_);

  cbWantedOnly_ = new QCheckBox {tr ("Only Wanted"), filterBar_};
  cbWantedOnly_->setObjectName (QStringLiteral ("callRosterWantedOnly"));
  cbWantedOnly_->setToolTip (tr ("Show new DXCC entities and grids on this band, and stations marked Wanted by Decode Rules."));
  barLayout->addWidget (cbWantedOnly_);

  filterEdit_ = new QLineEdit {filterBar_};
  filterEdit_->setObjectName (QStringLiteral ("callRosterFilterEdit"));
  filterEdit_->setAccessibleName (tr ("Filter stations by callsign, grid, or DXCC"));
  filterEdit_->setPlaceholderText (tr ("Filter call / grid / DXCC…"));
  filterEdit_->setClearButtonEnabled (true);
  filterEdit_->setMinimumWidth (60);
  filterEdit_->installEventFilter (this);
  barLayout->addWidget (filterEdit_, 1);

  auto * hideBarBtn = new QToolButton {filterBar_};
  hideBarBtn->setObjectName (QStringLiteral ("callRosterCloseFilterBar"));
  hideBarBtn->setText (QStringLiteral ("×"));
  hideBarBtn->setAccessibleName (tr ("Hide quick filter bar"));
  hideBarBtn->setAutoRaise (true);
  hideBarBtn->setToolTip (tr ("Hide quick filter bar"));
  connect (hideBarBtn, &QToolButton::clicked, this, [this] {
      setQuickFilterBarVisible (false);
    });
  barLayout->addWidget (hideBarBtn);

  filterBar_->setVisible (false);
  root->addWidget (filterBar_);

  // Full-bleed compact table view (starts right at the top edge when filterBar_ is hidden)
  table_ = new QTableView {this};
  table_->setObjectName (QStringLiteral ("callRosterTableView"));
  table_->setAccessibleName (tr ("Call Roster stations"));
  table_->setModel (&proxy_);
  table_->setFrameShape (QFrame::NoFrame);
  table_->setShowGrid (false);
  table_->setAlternatingRowColors (true);
  table_->setWordWrap (false);
  table_->setSelectionBehavior (QAbstractItemView::SelectRows);
  table_->setSelectionMode (QAbstractItemView::SingleSelection);
  table_->setEditTriggers (QAbstractItemView::NoEditTriggers);
  table_->setSortingEnabled (true);
  table_->setContextMenuPolicy (Qt::CustomContextMenu);
  table_->verticalHeader ()->hide ();
  table_->verticalHeader ()->setSectionResizeMode (QHeaderView::Fixed);

  auto * header = table_->horizontalHeader ();
  header->setSectionsMovable (true);
  header->setSectionsClickable (true);
  header->setHighlightSections (false);
  header->setStretchLastSection (false);
  header->setContextMenuPolicy (Qt::CustomContextMenu);

  table_->viewport ()->installEventFilter (this);
  table_->installEventFilter (this);
  root->addWidget (table_, 1);

  callStatusLabel_ = new QLabel {this};
  callStatusLabel_->setObjectName (QStringLiteral ("callRosterCallStatusLabel"));
  callStatusLabel_->setAccessibleName (tr ("Call status notice"));
  callStatusLabel_->setWordWrap (true);
  callStatusLabel_->setMargin (4);
  callStatusLabel_->setVisible (false);
  Theme::setState (callStatusLabel_, Theme::State::Warning);
  root->addWidget (callStatusLabel_);

  auto * bottomRule = new QFrame {this};
  bottomRule->setFrameShape (QFrame::HLine);
  bottomRule->setFrameShadow (QFrame::Plain);
  bottomRule->setFixedHeight (1);
  root->addWidget (bottomRule);

  statusBar_ = new QWidget {this};
  statusBar_->setObjectName (QStringLiteral ("callRosterStatusBar"));
  auto * statusLayout = new QHBoxLayout {statusBar_};
  statusLayout->setContentsMargins (6, 2, 6, 2);
  statusLayout->setSpacing (8);

  countLabel_ = new QLabel {tr ("0 stations"), statusBar_};
  countLabel_->setObjectName (QStringLiteral ("callRosterCountLabel"));
  countLabel_->setAccessibleName (tr ("Station count"));
  statusLayout->addWidget (countLabel_);

  // Inline ARRL Digi stats (hidden outside ARRL Digi mode — takes zero extra vertical space)
  arrlStatsContainer_ = new QWidget {statusBar_};
  arrlStatsContainer_->setObjectName (QStringLiteral ("callRosterArrlFooter"));
  auto * arrlLayout = new QHBoxLayout {arrlStatsContainer_};
  arrlLayout->setContentsMargins (0, 0, 0, 0);
  arrlLayout->setSpacing (4);
  arrlLayout->addWidget (new QLabel {QStringLiteral ("•"), arrlStatsContainer_});
  arrlLayout->addWidget (new QLabel {tr ("Rate:"), arrlStatsContainer_});
  rateValue_ = new QLabel {QStringLiteral ("0"), arrlStatsContainer_};
  rateValue_->setObjectName (QStringLiteral ("callRosterRate"));
  rateValue_->setAccessibleName (tr ("ARRL Digi QSO rate"));
  arrlLayout->addWidget (rateValue_);
  arrlLayout->addWidget (new QLabel {tr ("Score:"), arrlStatsContainer_});
  scoreValue_ = new QLabel {QStringLiteral ("0"), arrlStatsContainer_};
  scoreValue_->setObjectName (QStringLiteral ("callRosterScore"));
  scoreValue_->setAccessibleName (tr ("ARRL Digi score"));
  arrlLayout->addWidget (scoreValue_);
  arrlLayout->addWidget (new QLabel {tr ("Bands:"), arrlStatsContainer_});
  bandChangesValue_ = new QLabel {QStringLiteral ("0"), arrlStatsContainer_};
  bandChangesValue_->setObjectName (QStringLiteral ("callRosterBandChanges"));
  bandChangesValue_->setAccessibleName (tr ("ARRL Digi band changes"));
  arrlLayout->addWidget (bandChangesValue_);
  arrlStatsContainer_->setVisible (false);
  statusLayout->addWidget (arrlStatsContainer_);

  statusLayout->addStretch (1);

  activeFiltersButton_ = new QToolButton {statusBar_};
  activeFiltersButton_->setObjectName (QStringLiteral ("callRosterActiveFilters"));
  activeFiltersButton_->setAutoRaise (true);
  activeFiltersButton_->setToolTip (tr ("Active filters — click to clear all filters."));
  activeFiltersButton_->setVisible (false);
  connect (activeFiltersButton_, &QToolButton::clicked, this, &CallRosterWidget::clearAllFilters);
  statusLayout->addWidget (activeFiltersButton_);

  callButton_ = new QPushButton {tr ("Call"), statusBar_};
  callButton_->setObjectName (QStringLiteral ("callRosterCallButton"));
  connect (callButton_, &QPushButton::pressed, this, [this] { pressedButtonCall_ = selectedCall (); });
  connect (callButton_, &QPushButton::clicked, this, [this] {
      auto const target = std::exchange (pressedButtonCall_, {});
      requestCall (target, callModifiers (QApplication::keyboardModifiers ()));
    });
  statusLayout->addWidget (callButton_);

  optionsButton_ = new QPushButton {tr ("Options"), statusBar_};
  optionsButton_->setObjectName (QStringLiteral ("callRosterOptionsButton"));
  optionsButton_->setToolTip (tr ("Filters, max age, visible columns, and font."));
  optionsButton_->setAccessibleDescription (optionsButton_->toolTip ());
  statusLayout->addWidget (optionsButton_);

  root->addWidget (statusBar_);

  auto * findShortcut = new QShortcut {QKeySequence::Find, this};
  findShortcut->setContext (Qt::WidgetWithChildrenShortcut);
  connect (findShortcut, &QShortcut::activated, this, [this] {
      setQuickFilterBarVisible (true);
      filterEdit_->setFocus (Qt::ShortcutFocusReason);
      filterEdit_->selectAll ();
    });

  buildOptionsMenu ();
  applyDefaultColumns ();

  // Wire filter bar widgets <-> setters
  connect (cbReadyOnly_, &QCheckBox::toggled, this, &CallRosterWidget::setReadyOnly);
  connect (cbHideWorked_, &QCheckBox::toggled, this, &CallRosterWidget::setHideWorkedOnBand);
  connect (cbWantedOnly_, &QCheckBox::toggled, this, &CallRosterWidget::setWantedOnly);
  connect (filterEdit_, &QLineEdit::textChanged, this, [this] (QString const& text) {
      proxy_.setSearchText (text);
      updateStatusStrip ();
    });
  connect (header, &QHeaderView::customContextMenuRequested,
           this, &CallRosterWidget::showHeaderContextMenu);
  connect (table_, &QTableView::customContextMenuRequested,
           this, &CallRosterWidget::showTableContextMenu);
}

void CallRosterWidget::buildOptionsMenu ()
{
  optionsMenu_ = new QMenu {this};
  optionsButton_->setMenu (optionsMenu_);

  // Filters
  actReadyOnly_ = optionsMenu_->addAction (tr ("CQ / Ready only"));
  actReadyOnly_->setCheckable (true);
  connect (actReadyOnly_, &QAction::toggled, this, &CallRosterWidget::setReadyOnly);

  actHideWorked_ = optionsMenu_->addAction (tr ("Hide worked on band (B4)"));
  actHideWorked_->setCheckable (true);
  connect (actHideWorked_, &QAction::toggled, this, &CallRosterWidget::setHideWorkedOnBand);

  actWantedOnly_ = optionsMenu_->addAction (tr ("Only Wanted"));
  actWantedOnly_->setCheckable (true);
  connect (actWantedOnly_, &QAction::toggled, this, &CallRosterWidget::setWantedOnly);

  actShowFilterBar_ = optionsMenu_->addAction (tr ("Show Quick Filter Bar"));
  actShowFilterBar_->setCheckable (true);
  connect (actShowFilterBar_, &QAction::toggled, this, &CallRosterWidget::setQuickFilterBarVisible);

  optionsMenu_->addSeparator ();

  // Inline Max Age spinbox inside the Options menu
  auto * ageRow = new QWidget {optionsMenu_};
  auto * ageLayout = new QHBoxLayout {ageRow};
  ageLayout->setContentsMargins (12, 4, 12, 4);
  ageLayout->setSpacing (8);
  auto * ageLabel = new QLabel {tr ("Max Age:"), ageRow};
  ageLayout->addWidget (ageLabel);
  ageSpinBox_ = new QSpinBox {ageRow};
  ageSpinBox_->setObjectName (QStringLiteral ("callRosterAgeSpinBox"));
  ageSpinBox_->setAccessibleName (tr ("Maximum station age in minutes"));
  ageSpinBox_->setRange (1, CallRosterModel::kMaxAgeSeconds / 60);
  ageSpinBox_->setValue (CallRosterModel::kDefaultMaxAgeSeconds / 60);
  ageSpinBox_->setSuffix (tr (" min"));
  ageSpinBox_->setToolTip (tr ("Remove stations not heard within this many minutes."));
  ageLabel->setBuddy (ageSpinBox_);
  ageLayout->addWidget (ageSpinBox_);
  auto * ageAction = new QWidgetAction {optionsMenu_};
  ageAction->setDefaultWidget (ageRow);
  optionsMenu_->addAction (ageAction);
  connect (ageSpinBox_, QOverload<int>::of (&QSpinBox::valueChanged), this, [this] (int mins) {
      model_->setMaxAgeSeconds (mins * 60);
      tickNow (QDateTime::currentMSecsSinceEpoch ());
    });

  actUseDecodeHighlights_ = optionsMenu_->addAction (tr ("Use Decode Highlight Colors"));
  actUseDecodeHighlights_->setCheckable (true);
  actUseDecodeHighlights_->setChecked (true);
  connect (actUseDecodeHighlights_, &QAction::toggled, this, &CallRosterWidget::setUseDecodeHighlights);

  optionsMenu_->addSeparator ();

  // Columns submenu
  columnsMenu_ = optionsMenu_->addMenu (tr ("Columns"));
  columnActions_.clear ();
  columnActions_.reserve (CallRosterModel::ColumnCount);
  for (int col = 0; col < CallRosterModel::ColumnCount; ++col)
    {
      auto const c = static_cast<CallRosterModel::Column> (col);
      auto * act = columnsMenu_->addAction (CallRosterModel::columnTitle (c));
      act->setCheckable (true);
      connect (act, &QAction::toggled, this, [this, col] (bool visible) {
          if (!visible && col == CallRosterModel::Call)
            {
              QSignalBlocker block {columnActions_.at (col)};
              columnActions_.at (col)->setChecked (true);
              return;
            }
          if (col == CallRosterModel::Points) arrlAutoShownPoints_ = false;
          table_->setColumnHidden (col, !visible);
          fitElasticColumns ();
        });
      columnActions_.push_back (act);
    }
  columnsMenu_->addSeparator ();
  connect (columnsMenu_->addAction (tr ("Reset Default Columns")), &QAction::triggered,
           this, &CallRosterWidget::applyDefaultColumns);

  // Font submenu
  auto * fontMenu = optionsMenu_->addMenu (tr ("Font"));
  connect (fontMenu->addAction (tr ("Choose Table Font…")), &QAction::triggered,
           this, &CallRosterWidget::chooseCustomFont);
  connect (fontMenu->addAction (tr ("Use Decoded Text Font")), &QAction::triggered,
           this, &CallRosterWidget::resetCustomFont);

  optionsMenu_->addSeparator ();
  connect (optionsMenu_->addAction (tr ("Clear Roster")), &QAction::triggered,
           this, &CallRosterWidget::clearStations);
}

void CallRosterWidget::applyDefaultColumns ()
{
  auto const defaults = CallRosterModel::defaultVisibleColumns ();
  auto * header = table_->horizontalHeader ();

  bool const prevAdjusting = adjustingColumns_;
  adjustingColumns_ = true;
  userResizedColumns_ = false;
  for (int logical = 0; logical < CallRosterModel::ColumnCount; ++logical)
    {
      int const vis = header->visualIndex (logical);
      if (vis != logical) header->moveSection (vis, logical);
      bool const visible = defaults.contains (static_cast<CallRosterModel::Column> (logical));
      table_->setColumnHidden (logical, !visible);
    }
  table_->sortByColumn (CallRosterModel::Age, Qt::AscendingOrder);
  arrlAutoShownPoints_ = false;
  adjustingColumns_ = prevAdjusting;
  fitElasticColumns ();
  syncColumnActions ();
}

void CallRosterWidget::syncColumnActions ()
{
  for (int col = 0; col < columnActions_.size (); ++col)
    {
      QSignalBlocker block {columnActions_.at (col)};
      columnActions_.at (col)->setChecked (!table_->isColumnHidden (col));
    }
}

void CallRosterWidget::setArrlDigiMode (bool arrlDigi)
{
  if (arrlDigiMode_ != arrlDigi)
    {
      arrlDigiMode_ = arrlDigi;
      arrlStatsContainer_->setVisible (arrlDigiMode_);
      if (arrlDigiMode_)
        {
          if (table_->isColumnHidden (CallRosterModel::Points))
            {
              table_->setColumnHidden (CallRosterModel::Points, false);
              arrlAutoShownPoints_ = true;
              syncColumnActions ();
              fitElasticColumns ();
            }
        }
      else if (arrlAutoShownPoints_)
        {
          table_->setColumnHidden (CallRosterModel::Points, true);
          arrlAutoShownPoints_ = false;
          syncColumnActions ();
          fitElasticColumns ();
        }
    }
}

void CallRosterWidget::changeFont (QFont const& defaultFont)
{
  defaultFont_ = defaultFont;
  if (!useCustomFont_)
    {
      applyEffectiveFont ();
    }
}

void CallRosterWidget::applyEffectiveFont ()
{
  QFont const& active = useCustomFont_ ? customFont_ : defaultFont_;
  table_->setFont (active);
  table_->setStyleSheet (font_as_stylesheet (active));
  fitRowHeight ();
  fitElasticColumns ();
  updateGeometry ();
}

void CallRosterWidget::fitRowHeight ()
{
  table_->ensurePolished ();
  table_->verticalHeader ()->setMinimumSectionSize (1);
  table_->verticalHeader ()->setDefaultSectionSize (table_->fontMetrics ().height () + 4);
}

void CallRosterWidget::fitElasticColumns ()
{
  if (!table_ || userResizedColumns_ || adjustingColumns_) return;
  auto * header = table_->horizontalHeader ();
  int const sortSection = header->sortIndicatorSection ();
  QFont const tableFont = table_->font ();
  QFont const headerFont = header->font ();

  int fixedSum = 0;
  int totalWeight = 0;
  int minElasticSum = 0;
  QVector<int> elasticCols;
  QVector<int> elasticMins;
  QVector<int> elasticWeights;

  adjustingColumns_ = true;

  for (int c = 0; c < CallRosterModel::ColumnCount; ++c)
    {
      if (table_->isColumnHidden (c)) continue;
      auto const col = static_cast<CallRosterModel::Column> (c);
      bool const sorted = (c == sortSection);
      int const weight = elasticWeight (col);
      if (weight > 0)
        {
          int const minW = columnMetricWidth (col, tableFont, headerFont, sorted, true);
          elasticCols.push_back (c);
          elasticMins.push_back (minW);
          elasticWeights.push_back (weight);
          minElasticSum += minW;
          totalWeight += weight;
        }
      else
        {
          int const w = columnMetricWidth (col, tableFont, headerFont, sorted, false);
          table_->setColumnWidth (c, w);
          fixedSum += w;
        }
    }

  if (!elasticCols.isEmpty ())
    {
      int const avail = table_->viewport ()->width ();
      if (avail <= 0)
        {
          for (int c : elasticCols)
            {
              auto const col = static_cast<CallRosterModel::Column> (c);
              table_->setColumnWidth (c, columnMetricWidth (col, tableFont, headerFont, c == sortSection, false));
            }
        }
      else
        {
          int const extra = qMax (0, avail - fixedSum - minElasticSum);
          int distributed = 0;
          for (int i = 0; i < elasticCols.size (); ++i)
            {
              int const share = (i + 1 == elasticCols.size ())
                ? (extra - distributed)
                : (extra * elasticWeights[i]) / totalWeight;
              distributed += share;
              table_->setColumnWidth (elasticCols[i], elasticMins[i] + share);
            }
        }
    }

  adjustingColumns_ = false;
}

void CallRosterWidget::refreshThemeColors ()
{
  CallRosterPalette pal;
  if (Theme::systemContrast ())
    {
      auto const hi = Theme::systemColors (QPalette::Highlight, QPalette::HighlightedText);
      pal.directedBg = hi.background;
      pal.directedFg = hi.foreground;
      pal.directedCellBg = hi.background;
      pal.directedCellFg = hi.foreground;
      pal.workedFg = table_->palette ().color (QPalette::Disabled, QPalette::Text);
    }
  else
    {
      auto const dx = Theme::textColors (Theme::Text::DxCall);
      pal.directedBg = dx.background;
      pal.directedFg = dx.foreground;
      auto const directedCell = Theme::colors (Theme::State::Transmit);
      pal.directedCellBg = directedCell.background;
      pal.directedCellFg = directedCell.foreground;

      switch (Theme::activeId ())
        {
        case Theme::Id::Dark:
          pal.newEntityFg = QColor (QStringLiteral ("#7cb7ff"));
          pal.newGridFg = QColor (QStringLiteral ("#c4b5fd"));
          pal.workedFg = QColor (QStringLiteral ("#8b949e"));
          break;
        case Theme::Id::ColorblindSafe:
          pal.newEntityFg = QColor (QStringLiteral ("#005a9c"));
          pal.newGridFg = QColor (QStringLiteral ("#9e3f77"));
          pal.workedFg = QColor (QStringLiteral ("#6b7280"));
          break;
        case Theme::Id::NightRed:
          pal.newEntityFg = QColor (QStringLiteral ("#ff0000"));
          pal.newGridFg = QColor (QStringLiteral ("#ee0000"));
          pal.workedFg = QColor (QStringLiteral ("#cc0000"));
          break;
        case Theme::Id::Light:
        case Theme::Id::Count:
          pal.newEntityFg = QColor (QStringLiteral ("#1d4ed8"));
          pal.newGridFg = QColor (QStringLiteral ("#6d28d9"));
          pal.workedFg = QColor (QStringLiteral ("#6b7280"));
          break;
        }
    }

  model_->setPalette (pal);
}

void CallRosterWidget::clearStations ()
{
  model_->clearStations ();
}

void CallRosterWidget::setRate (int rate)
{
  rateValue_->setText (QString::number (rate));
}

void CallRosterWidget::setScore (int score)
{
  scoreValue_->setText (QLocale (QLocale::English).toString (score));
}

void CallRosterWidget::setBandChanges (int bandChanges)
{
  Theme::setState (bandChangesValue_, bandChanges >= 8 ? Theme::State::Error : Theme::State::Normal);
  bandChangesValue_->setText (QString::number (bandChanges));
}

bool CallRosterWidget::readyOnly () const
{
  return proxy_.readyOnly ();
}

bool CallRosterWidget::hideWorkedOnBand () const
{
  return proxy_.hideWorkedOnBand ();
}

bool CallRosterWidget::wantedOnly () const
{
  return proxy_.wantedOnly ();
}

bool CallRosterWidget::quickFilterBarVisible () const
{
  return !filterBar_->isHidden ();
}

bool CallRosterWidget::useDecodeHighlights () const
{
  return model_->useDecodeHighlights ();
}

int CallRosterWidget::maxAgeSeconds () const
{
  return model_->maxAgeSeconds ();
}

void CallRosterWidget::setReadyOnly (bool enabled)
{
  proxy_.setReadyOnly (enabled);
  {
    QSignalBlocker b1 {cbReadyOnly_};
    QSignalBlocker b2 {actReadyOnly_};
    cbReadyOnly_->setChecked (enabled);
    actReadyOnly_->setChecked (enabled);
  }
  updateStatusStrip ();
}

void CallRosterWidget::setHideWorkedOnBand (bool enabled)
{
  proxy_.setHideWorkedOnBand (enabled);
  {
    QSignalBlocker b1 {cbHideWorked_};
    QSignalBlocker b2 {actHideWorked_};
    cbHideWorked_->setChecked (enabled);
    actHideWorked_->setChecked (enabled);
  }
  updateStatusStrip ();
}

void CallRosterWidget::setWantedOnly (bool enabled)
{
  proxy_.setWantedOnly (enabled);
  QSignalBlocker checkBox {cbWantedOnly_};
  QSignalBlocker action {actWantedOnly_};
  cbWantedOnly_->setChecked (enabled);
  actWantedOnly_->setChecked (enabled);
  updateStatusStrip ();
}

void CallRosterWidget::setMaxAgeSeconds (int seconds)
{
  model_->setMaxAgeSeconds (seconds);
  int const clamped = model_->maxAgeSeconds ();
  QSignalBlocker block {ageSpinBox_};
  ageSpinBox_->setValue (qBound (ageSpinBox_->minimum (), (clamped + 30) / 60, ageSpinBox_->maximum ()));
}

void CallRosterWidget::setQuickFilterBarVisible (bool visible)
{
  filterBar_->setVisible (visible);
  QSignalBlocker block {actShowFilterBar_};
  actShowFilterBar_->setChecked (visible);
}

void CallRosterWidget::setUseDecodeHighlights (bool enabled)
{
  model_->setUseDecodeHighlights (enabled);
  QSignalBlocker block {actUseDecodeHighlights_};
  actUseDecodeHighlights_->setChecked (enabled);
}

void CallRosterWidget::setCallEnabled (bool enabled)
{
  callEnabled_ = enabled;
  updateCallAction ();
}

void CallRosterWidget::setQuickCallEnabled (bool enabled)
{
  if (quickCallEnabled_ == enabled) return;
  quickCallEnabled_ = enabled;
  updateCallAction ();
}

void CallRosterWidget::showCallStatus (QString const& text)
{
  if (text.isEmpty ())
    {
      callStatusTimer_.stop ();
      callStatusLabel_->clear ();
      callStatusLabel_->hide ();
      return;
    }
  callStatusLabel_->setText (text);
  callStatusLabel_->setToolTip (text);
  callStatusLabel_->show ();
  callStatusTimer_.start ();
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  if (QAccessible::isActive ())
    {
      QAccessibleAnnouncementEvent ev {callStatusLabel_, text};
      ev.setPoliteness (QAccessible::AnnouncementPoliteness::Polite);
      QAccessible::updateAccessibility (&ev);
    }
#endif
}

void CallRosterWidget::tickNow (qint64 nowMs)
{
  model_->tick (nowMs);
}

void CallRosterWidget::loadSettings ()
{
  if (!settings_) return;
  SettingsGroup group {settings_, "ActiveStations/CallRoster"};

  int const maxAgeSecs = settings_->value ("MaxAgeSeconds", model_->maxAgeSeconds ()).toInt ();
  setMaxAgeSeconds (maxAgeSecs);

  setReadyOnly (settings_->value ("ReadyOnly", false).toBool ());
  setHideWorkedOnBand (settings_->value ("HideWorkedOnBand", false).toBool ());
  setWantedOnly (settings_->value ("WantedOnly", false).toBool ());
  setQuickFilterBarVisible (settings_->value ("ShowFilterBar", false).toBool ());
  setUseDecodeHighlights (settings_->value ("UseDecodeHighlights", true).toBool ());

  useCustomFont_ = settings_->value ("UseCustomFont", false).toBool ();
  if (useCustomFont_)
    {
      auto const fontStr = font_setting (*settings_, "CustomFont");
      if (fontStr.isEmpty () || !customFont_.fromString (fontStr))
        {
          useCustomFont_ = false;
        }
    }

  SettingsGroup columns {settings_, columnLayoutGroup};
  auto const headerState = settings_->value ("HeaderState").toByteArray ();
  if (!headerState.isEmpty ())
    {
      userResizedColumns_ = settings_->value ("CustomColumnWidths", false).toBool ();
      bool const prevAdjusting = adjustingColumns_;
      adjustingColumns_ = true;
      table_->horizontalHeader ()->restoreState (headerState);
      table_->setColumnHidden (CallRosterModel::Call, false);
      if (settings_->value ("ArrlAutoShownPoints", false).toBool () && !arrlDigiMode_)
        {
          table_->setColumnHidden (CallRosterModel::Points, true);
        }
      adjustingColumns_ = prevAdjusting;
    }

  int const sortCol = settings_->value ("SortColumn", int (CallRosterModel::Age)).toInt ();
  int const sortOrd = settings_->value ("SortOrder", int (Qt::AscendingOrder)).toInt ();
  if (sortCol >= 0 && sortCol < CallRosterModel::ColumnCount)
    {
      table_->sortByColumn (sortCol, sortOrd == int (Qt::DescendingOrder)
                                       ? Qt::DescendingOrder : Qt::AscendingOrder);
    }

  fitElasticColumns ();
  syncColumnActions ();
}

void CallRosterWidget::saveSettings ()
{
  if (!settings_) return;
  SettingsGroup group {settings_, "ActiveStations/CallRoster"};
  settings_->setValue ("MaxAgeSeconds", model_->maxAgeSeconds ());
  settings_->setValue ("ReadyOnly", readyOnly ());
  settings_->setValue ("HideWorkedOnBand", hideWorkedOnBand ());
  settings_->setValue ("WantedOnly", wantedOnly ());
  settings_->setValue ("ShowFilterBar", quickFilterBarVisible ());
  settings_->setValue ("UseDecodeHighlights", useDecodeHighlights ());
  settings_->setValue ("UseCustomFont", useCustomFont_);
  if (useCustomFont_)
    {
      set_font_setting (*settings_, "CustomFont", customFont_);
    }
  if (table_)
    {
      SettingsGroup columns {settings_, columnLayoutGroup};
      settings_->setValue ("ArrlAutoShownPoints", arrlAutoShownPoints_);
      auto const * header = table_->horizontalHeader ();
      settings_->setValue ("HeaderState", header->saveState ());
      settings_->setValue ("CustomColumnWidths", userResizedColumns_);
      settings_->setValue ("SortColumn", header->sortIndicatorSection ());
      settings_->setValue ("SortOrder", int (header->sortIndicatorOrder ()));
    }
}

void CallRosterWidget::updateStatusStrip ()
{
  int const total = model_->rowCount ();
  int const shown = proxy_.rowCount ();
  if (shown != total)
    {
      countLabel_->setText (tr ("%1 / %2 stations").arg (shown).arg (total));
      countLabel_->setToolTip (tr ("Band Activity settings (CQ only, BP), Decode Rules and roster filters affect which stations appear."));
    }
  else
    {
      countLabel_->setText (total == 1 ? tr ("1 station") : tr ("%1 stations").arg (total));
      countLabel_->setToolTip ({});
    }

  QStringList filters;
  if (proxy_.readyOnly ()) filters << tr ("CQ/Ready");
  if (proxy_.hideWorkedOnBand ()) filters << tr ("Hide B4");
  if (proxy_.wantedOnly ()) filters << tr ("Only Wanted");
  if (!proxy_.searchText ().isEmpty ()) filters << QStringLiteral ("\"%1\"").arg (proxy_.searchText ());

  if (filters.isEmpty ())
    {
      activeFiltersButton_->setVisible (false);
    }
  else
    {
      auto const list = filters.join (QStringLiteral (", "));
      activeFiltersButton_->setText (filters.size () == 1 ? tr ("%1 ×").arg (list)
                                                         : tr ("%1 filters ×").arg (filters.size ()));
      activeFiltersButton_->setAccessibleName (tr ("Clear roster filters: %1").arg (list));
      activeFiltersButton_->setToolTip (activeFiltersButton_->accessibleName ());
      activeFiltersButton_->setVisible (true);
    }
}

void CallRosterWidget::clearAllFilters ()
{
  setReadyOnly (false);
  setHideWorkedOnBand (false);
  setWantedOnly (false);
  filterEdit_->clear ();
  updateStatusStrip ();
}

CallRosterWidget::CallTarget CallRosterWidget::callTarget (QModelIndex const& index) const
{
  if (!index.isValid () || !index.data (CallRosterModel::CallableRole).toBool ()) return {};
  return {index.siblingAtColumn (CallRosterModel::Call), index.data (CallRosterModel::CallRole).toString ()};
}

CallRosterWidget::CallTarget CallRosterWidget::selectedCall () const
{
  auto const * selection = table_->selectionModel ();
  if (!selection) return {};
  auto const selected = selection->selectedRows (CallRosterModel::Call);
  return selected.isEmpty () ? CallTarget {} : callTarget (selected.constFirst ());
}

void CallRosterWidget::updateCallAction ()
{
  auto const target = selectedCall ();
  bool const hasSelection = table_ && table_->selectionModel ()
                            && !table_->selectionModel ()->selectedRows (CallRosterModel::Call).isEmpty ();
  callButton_->setText (quickCallEnabled_ ? tr ("Call (Tx)") : tr ("Call"));
  callButton_->setEnabled (callEnabled_ && !target.call.isEmpty ());
  if (!callEnabled_)
    callButton_->setToolTip (tr ("Calling requires live FT8 or FT4 reception."));
  else if (target.call.isEmpty ())
    callButton_->setToolTip (hasSelection ? tr ("This decode cannot start a new call.")
                                          : tr ("Select a live FT8 or FT4 station to call."));
  else if (quickCallEnabled_)
    callButton_->setToolTip (tr ("Call %1 and enable Tx (Enter). Hold Alt to select without Tx.")
                               .arg (target.call));
  else
    callButton_->setToolTip (tr ("Select %1 in main window without enabling Tx (Enter).")
                               .arg (target.call));
  callButton_->setAccessibleDescription (callButton_->toolTip ());
}

void CallRosterWidget::requestCall (CallTarget const& target, Qt::KeyboardModifiers modifiers)
{
  if (!callEnabled_)
    {
      showCallStatus (tr ("Calling requires live FT8 or FT4 reception."));
      return;
    }
  if (target.call.isEmpty ()) return;
  if (target.index.isValid () && !target.index.data (CallRosterModel::CallableRole).toBool ())
    {
      showCallStatus (tr ("This decode cannot start a new call."));
      return;
    }
  quint64 const decodeId = target.index.isValid ()
    ? target.index.data (CallRosterModel::DecodeIdRole).toULongLong () : 0;
  showCallStatus ({});
  emit callRequested (target.call, decodeId, modifiers);
}

void CallRosterWidget::showHeaderContextMenu (QPoint const& pos)
{
  syncColumnActions ();
  columnsMenu_->popup (table_->horizontalHeader ()->mapToGlobal (pos));
}

void CallRosterWidget::showTableContextMenu (QPoint const& pos)
{
  auto const proxyIdx = table_->indexAt (pos);
  QMenu menu {this};

  if (proxyIdx.isValid ())
    {
      auto const srcIdx = proxy_.mapToSource (proxyIdx);
      auto const * entry = model_->entryAt (srcIdx.row ());
      if (entry)
        {
          auto const call = entry->call;
          auto const grid = entry->grid;
          auto const target = callTarget (proxyIdx);
          if (callEnabled_ && !target.call.isEmpty ())
            {
              connect (menu.addAction (tr ("Call %1").arg (call)), &QAction::triggered, this, [this, target] {
                  requestCall (target, callModifiers (QApplication::keyboardModifiers ()));
                });
            }
          connect (menu.addAction (tr ("Copy Callsign (%1)").arg (call)), &QAction::triggered, this, [call] {
              if (auto * cb = QGuiApplication::clipboard ()) cb->setText (call);
            });
          if (!grid.isEmpty ())
            {
              connect (menu.addAction (tr ("Copy Grid (%1)").arg (grid)), &QAction::triggered, this, [grid] {
                  if (auto * cb = QGuiApplication::clipboard ()) cb->setText (grid);
                });
            }
          menu.addSeparator ();
        }
    }

  syncColumnActions ();
  menu.addMenu (columnsMenu_);
  auto * filterBarAct = menu.addAction (tr ("Show Quick Filter Bar"));
  filterBarAct->setCheckable (true);
  filterBarAct->setChecked (quickFilterBarVisible ());
  connect (filterBarAct, &QAction::toggled, this, &CallRosterWidget::setQuickFilterBarVisible);
  menu.addSeparator ();
  connect (menu.addAction (tr ("Clear Roster")), &QAction::triggered, this, &CallRosterWidget::clearStations);
  menu.exec (table_->viewport ()->mapToGlobal (pos));
}

void CallRosterWidget::chooseCustomFont ()
{
  bool ok = false;
  QFont const initial = useCustomFont_ ? customFont_ : defaultFont_;
  QFont const chosen = QFontDialog::getFont (&ok, initial, this, tr ("Call Roster Font"));
  if (!ok) return;
  customFont_ = chosen;
  useCustomFont_ = true;
  applyEffectiveFont ();
}

void CallRosterWidget::resetCustomFont ()
{
  useCustomFont_ = false;
  applyEffectiveFont ();
}

void CallRosterWidget::showEvent (QShowEvent * event)
{
  QWidget::showEvent (event);
  if (event->spontaneous ()) return;
  fitRowHeight ();
  fitElasticColumns ();
  tickTimer_.start ();
  tickNow (QDateTime::currentMSecsSinceEpoch ());
}

void CallRosterWidget::hideEvent (QHideEvent * event)
{
  if (event->spontaneous ())
    {
      QWidget::hideEvent (event);
      return;
    }
  tickTimer_.stop ();
  pressedCall_ = {};
  pressedButtonCall_ = {};
  showCallStatus ({});
  saveSettings ();
  QWidget::hideEvent (event);
}

bool CallRosterWidget::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == table_->viewport () && event->type () == QEvent::Resize)
    {
      fitElasticColumns ();
    }

  if (watched == filterEdit_ && event->type () == QEvent::KeyPress)
    {
      auto const * key = static_cast<QKeyEvent *> (event);
      if (key->key () == Qt::Key_Escape)
        {
          if (!filterEdit_->text ().isEmpty ())
            filterEdit_->clear ();
          else
            table_->setFocus (Qt::BacktabFocusReason);
          return true;
        }
    }

  if (watched == table_ && event->type () == QEvent::KeyPress)
    {
      auto const * key = static_cast<QKeyEvent *> (event);
      if (key->key () == Qt::Key_Return || key->key () == Qt::Key_Enter)
        {
          if (!key->isAutoRepeat ()) requestCall (selectedCall (), callModifiers (key->modifiers ()));
          return true;
        }
    }

  if (watched == table_->viewport ()
      && (event->type () == QEvent::MouseButtonPress || event->type () == QEvent::MouseButtonDblClick))
    {
      auto const * mouse = static_cast<QMouseEvent *> (event);
      auto const index = table_->indexAt (mouse->pos ());
      bool const onCall = mouse->button () == Qt::LeftButton && index.column () == CallRosterModel::Call;
      if (event->type () == QEvent::MouseButtonPress)
        {
          pressedCall_ = onCall ? callTarget (index) : CallTarget {};
        }
      else if (mouse->button () == Qt::LeftButton)
        {
          if (onCall)
            {
              auto const target = callTarget (index);
              if (!pressedCall_.call.isEmpty () && pressedCall_.call == target.call)
                {
                  requestCall (target, callModifiers (mouse->modifiers ()));
                }
              else if (!pressedCall_.call.isEmpty ())
                {
                  showCallStatus (tr ("Row changed under pointer. Select the station again."));
                }
              pressedCall_ = {};
              return true;
            }
          if (!pressedCall_.call.isEmpty ())
            {
              showCallStatus (tr ("Row changed under pointer. Select the station again."));
              pressedCall_ = {};
              return true;
            }
        }
    }
  return QWidget::eventFilter (watched, event);
}
