#include "activeStations.h"
#include "WindowGeometryGuard.hpp"

#include <QSettings>
#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableView>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QDateTime>
#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>
#include <algorithm>
#include <memory>
#include <utility>

#include "CallRosterWidget.hpp"
#include "PanelControlRow.hpp"
#include "SettingsGroup.hpp"
#include "Theme.hpp"
#include "qt_helpers.hpp"
#include "DaysCalendar.hpp"
#include "ui_activeStations.h"

#include "moc_activeStations.cpp"

namespace
{
  // QStackedLayout reports its preferred height as the minimum for a given
  // width. Only the visible page's controls need space above or below its list.
  class StationPagesLayout final : public QVBoxLayout
  {
  public:
    explicit StationPagesLayout (QStackedWidget * stack)
      : QVBoxLayout {stack->parentWidget ()}, stack_ {stack}
    {
      setContentsMargins (0, 0, 0, 0);
      addWidget (stack);
    }

    int minimumHeightForWidth (int width) const override
    {
      auto * page = stack_->currentWidget ();
      if (!page) return -1;
      page->ensurePolished ();
      auto const margins = page->contentsMargins ();
      return page->layout ()->minimumHeightForWidth (width - margins.left () - margins.right ())
        + margins.top () + margins.bottom ();
    }

  private:
    QStackedWidget * stack_;
  };

  QVector<QDate> sortedDays (QSet<QDate> const& days)
  {
    return DaysCalendar::sorted (days);
  }

  // "2026-10-31, 2026-11-01" (ISO, oldest first), or "none".
  QString daysText (QSet<QDate> const& days)
  {
    return DaysCalendar::text (days, QObject::tr ("none"));
  }
}

ActiveStations::ActiveStations(QSettings * settings, QFont const& font, QWidget *parent,
                               CallRosterModel * rosterModel) :
  QWidget(parent),
  settings_ {settings},
  ui(new Ui::ActiveStations)
{
  m_stack = new QStackedWidget {this};
  m_stack->setObjectName (QStringLiteral ("activeStationsStack"));
  new StationPagesLayout {m_stack};

  m_callRoster = new CallRosterWidget {settings_, font, m_stack, rosterModel};
  m_callRoster->setObjectName (QStringLiteral ("callRosterWidget"));
  m_stack->addWidget (m_callRoster);

  m_legacyPage = new QWidget {m_stack};
  m_legacyPage->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Ignored);
  m_legacyPage->setObjectName (QStringLiteral ("legacyActiveStationsPage"));
  ui->setupUi (m_legacyPage);
  if (!isWindow ())
    {
      ui->verticalLayout->setContentsMargins (4, 4, 4, 4);
      auto * filters = new PanelControlRow;
      for (auto * control : {static_cast<QWidget *> (ui->sbMaxAge), static_cast<QWidget *> (ui->cbWantedOnly),
                             static_cast<QWidget *> (ui->cbReadyOnly)})
        {
          ui->gridLayout_2->removeWidget (control);
          filters->addControl (control);
        }
      filters->addStretch ();
      ui->gridLayout_2->addLayout (filters, 0, 0, 1, 6);
    }
  m_stack->addWidget (m_legacyPage);

  setWindowTitle (QApplication::applicationName () + " - " + tr ("Active Stations"));
  if (isWindow ())
    {
      resize (720, 380);
    }

  auto * list = ui->RecentStationsPlainTextEdit;
  list->setReadOnly (true);
  list->setLineWrapMode (QPlainTextEdit::NoWrap);
  connect (list->horizontalScrollBar (), &QScrollBar::valueChanged, this,
           [this] (int offset) { ui->header_label2->move (-offset, 0); });
  list->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  list->setAccessibleName (tr ("Active stations"));
  list->viewport ()->installEventFilter (this);
  list->viewport ()->setMouseTracking (true);
  connect (list->verticalScrollBar (), &QScrollBar::valueChanged, this, [this] {updateHover ();});
  ui->sbMaxAge->setAccessibleName (tr ("Maximum age (T/R periods)"));
  ui->sbMaxRecent->setAccessibleName (tr ("Maximum stations"));
  ui->label->setBuddy (ui->rate);
  ui->label_2->setBuddy (ui->score);
  ui->label_3->setBuddy (ui->bandChanges);
  ui->bandChanges->setAccessibleName (tr ("Band changes"));
  ui->score->setAccessibleName (tr ("Score"));
  for (auto * box : {ui->cbWantedOnly, ui->cbReadyOnly, ui->cbWantedDays})
    box->setFocusPolicy (Qt::StrongFocus);
  ui->pbWantedDays->setFocusPolicy (Qt::StrongFocus);
  changeFont (font);
  read_settings ();
  setupUi(DisplayMode::Standard);

  connect(ui->cbReadyOnly, &QCheckBox::toggled, this, &ActiveStations::on_cbReadyOnly_toggled);
  connect(ui->cbWantedOnly, &QCheckBox::toggled, this, &ActiveStations::on_cbWantedOnly_toggled);
  connect(ui->cbWantedDays, &QCheckBox::toggled, this, &ActiveStations::wantedDaysChanged);
  connect(ui->pbWantedDays, &QToolButton::clicked, this, &ActiveStations::chooseWantedDays);
  connect(m_callRoster, &CallRosterWidget::callRequested,
          this, &ActiveStations::callRosterCallRequested);
}

ActiveStations::~ActiveStations()
{
  write_settings ();
}

void ActiveStations::keyPressEvent (QKeyEvent * event)
{
  if (isWindow () && event->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  QWidget::keyPressEvent (event);
}

void ActiveStations::changeFont (QFont const& font)
{
  ui->header_label2->setStyleSheet (font_as_stylesheet (font));
  fitStationHeader ();
  ui->RecentStationsPlainTextEdit->setStyleSheet (font_as_stylesheet (font));
  if (m_callRoster) m_callRoster->changeFont (font);
  updateGeometry ();
}

void ActiveStations::clearStations() {
  m_textbuffer.clear();
  m_decodes_by_frequency.clear();
}

void ActiveStations::addLine(QString line) {
  QString m_textbuffer = "";
  // "012700  -1  0.2  210 ~  KJ7COA JA2HGF -14"
  unsigned freq = line.mid(16, 4).toUInt();
  m_decodes_by_frequency[freq] = line;
  // show them in frequency order
  QMap<int, QString>::const_iterator i = m_decodes_by_frequency.constBegin();
  m_textbuffer.clear();
  while (i != m_decodes_by_frequency.constEnd()) {
    m_textbuffer.append(i.value());
    ++i;
  }
  this->displayRecentStations(m_displayMode, m_textbuffer);
}

void ActiveStations::read_settings ()
{
  SettingsGroup group {settings_, "ActiveStations"};
  if (isWindow ())
    {
      auto const geom = settings_->value ("window/geometry").toByteArray ();
      WindowGeometryGuard::restore (*this, geom);
    }
  ui->sbMaxRecent->setValue(settings_->value("MaxRecent",10).toInt());
  ui->sbMaxAge->setValue(settings_->value("MaxAge",10).toInt());
  ui->cbReadyOnly->setChecked(settings_->value("ReadyOnly",false).toBool());
  ui->cbWantedOnly->setChecked(settings_->value("WantedOnly",false).toBool());
  m_wantedDays.clear ();
  for (auto const& text : settings_->value ("WantedDayList").toStringList ())
    {
      auto const day = QDate::fromString (text, Qt::ISODate);
      if (day.isValid ()) m_wantedDays.insert (day);
    }
  ui->cbWantedDays->setChecked (settings_->value ("WantedDays", false).toBool ());
  showWantedDays ();
}

void ActiveStations::write_settings ()
{
  SettingsGroup group {settings_, "ActiveStations"};
  if (isWindow ())
    {
      settings_->setValue ("window/geometry", saveGeometry ());
    }
  settings_->setValue("MaxRecent",ui->sbMaxRecent->value());
  settings_->setValue("MaxAge",ui->sbMaxAge->value());
  settings_->setValue("ReadyOnly",ui->cbReadyOnly->isChecked());
  settings_->setValue("WantedOnly",ui->cbWantedOnly->isChecked());
  settings_->setValue ("WantedDays", ui->cbWantedDays->isChecked ());
  QStringList days;
  for (auto const& day : sortedDays (m_wantedDays)) days << day.toString (Qt::ISODate);
  settings_->setValue ("WantedDayList", days);
}

void ActiveStations::setupUi(DisplayMode mode) {
  ui->rate->setAccessibleName (mode == DisplayMode::Q65 ? tr ("QSOs") : tr ("Rate"));
  ui->cbReadyOnly->setAccessibleName (mode == DisplayMode::Q65 ? tr ("CQ only") : tr ("Ready only"));
  ui->cbWantedOnly->setAccessibleName (mode == DisplayMode::Fox ? tr ("My call only") : tr ("Wanted only"));
  if (mode != m_displayMode && mode == DisplayMode::Fox) setClickOK(true);
  if (mode != m_displayMode) m_pressedQ65Row.clear();
  m_displayMode=mode;
  ui->cbReadyOnly->setText(" Ready only");
  ui->cbWantedOnly->setText(tr("# Wanted only"));
  ui->label->setText("Rate:");
  if(mode==DisplayMode::Q65) {
    ui->header_label2->setText("  N    Frx   Fsked  S/N  Q65  Call     Grid  Tx  Age");
    ui->label->setText("QSOs:");
    ui->cbReadyOnly->setText("* CQ only");
  } else if(mode==DisplayMode::Q65Pileup) {
    ui->header_label2->setText("  N   Freq  Call    Grid   El   Age(h)");
  } else if(mode==DisplayMode::Fox) {
    ui->header_label2->setText("  UTC   dB   DT Freq    " + tr("Message"));
    ui->cbWantedOnly->setText(tr("My call only"));
  } else {
    ui->header_label2->setText("  N   Call    Grid   Az  S/N  Freq Tx Age Pts");
  }
  bool const standard = mode == DisplayMode::Standard;
  bool const numbered = standard || mode == DisplayMode::Q65;
  ui->bandChanges->setVisible(standard);
  ui->cbReadyOnly->setVisible(numbered);
  ui->cbWantedOnly->setVisible(mode != DisplayMode::Q65Pileup);
  // The chosen days only apply to the Q65 (QMAP) list's #, Wanted only and QSOs.
  ui->cbWantedDays->setVisible(mode == DisplayMode::Q65);
  ui->pbWantedDays->setVisible(mode == DisplayMode::Q65);
  ui->label_2->setVisible(standard);
  ui->label_3->setVisible(standard);
  ui->score->setVisible(standard);
  ui->sbMaxRecent->setVisible(standard);
  ui->sbMaxAge->setVisible(numbered);
  ui->label->setVisible(numbered);
  ui->rate->setVisible(numbered);

  fitStationHeader ();
  auto * page = standard ? static_cast<QWidget *> (m_callRoster) : m_legacyPage;
  bool const changed = m_stack->currentWidget () != page;
  bool const focusList = isWindow () ? changed || !focusWidget ()
                                    : changed && isAncestorOf (QApplication::focusWidget ());
  if (changed)
    {
      // Hidden controls must not set the minimum width of the other page.
      m_stack->currentWidget ()->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Ignored);
      page->setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Preferred);
      m_stack->setCurrentWidget (page);
    }
  if (focusList) focusStationList ();
}

void ActiveStations::fitStationHeader ()
{
  ui->header_label2->adjustSize ();
  ui->headerViewport->setFixedHeight (ui->header_label2->height ());
}

void ActiveStations::focusStationList ()
{
  if (showingRoster ()) m_callRoster->tableView ()->setFocus ();
  else ui->RecentStationsPlainTextEdit->setFocus ();
}

void ActiveStations::displayRecentStations(DisplayMode mode, QString const& t)
{
  if (mode != m_displayMode) setupUi(mode);
  if (mode == DisplayMode::Standard) return;

  ui->RecentStationsPlainTextEdit->setPlainText(t);
  applyLineFormatting ();
  updateHover ();
}

void ActiveStations::refreshThemeColors ()
{
  applyLineFormatting ();
  updateHover ();
  if (m_callRoster) m_callRoster->refreshThemeColors ();
}

void ActiveStations::applyLineFormatting ()
{
  static QRegularExpression const regex {QStringLiteral (" 30[ABCD] ")};
  auto const matchColors = Theme::systemContrast ()
    ? Theme::systemColors (QPalette::Highlight, QPalette::HighlightedText)
    : Theme::textColors (Theme::Text::Transmitted);

  QTextCursor cursor {ui->RecentStationsPlainTextEdit->document ()};
  for (auto block = ui->RecentStationsPlainTextEdit->document ()->begin ();
       block.isValid (); block = block.next ())
    {
      auto const text = block.text ();
      if (text.isEmpty ()) continue;
      cursor.setPosition (block.position ());
      cursor.movePosition (QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
      QTextCharFormat fmt;
      if (text.contains (regex))
        {
          fmt.setBackground (matchColors.background);
          fmt.setForeground (matchColors.foreground);
        }
      cursor.setCharFormat (fmt);
    }
}

int ActiveStations::maxRecent()
{
  return ui->sbMaxRecent->value();
}

int ActiveStations::maxAge()
{
  return ui->sbMaxAge->value();
}

bool ActiveStations::eventFilter(QObject *watched, QEvent *event)
{
  // Moving the text cursor to read or copy a decode must never call a station.
  auto *list = ui->RecentStationsPlainTextEdit;
  if (watched == list->viewport() && (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave))
    {
      m_hovering = event->type() == QEvent::MouseMove;
      if (m_hovering) m_hoverPos = static_cast<QMouseEvent *>(event)->pos();
      updateHover ();
    }
  bool const doubleClick = event->type() == QEvent::MouseButtonDblClick;
  if (watched != list->viewport() || (!doubleClick && event->type() != QEvent::MouseButtonPress))
    return QWidget::eventFilter(watched, event);

  auto const pressedRow = std::exchange(m_pressedQ65Row, QString{});
  if (!m_clickOK || (doubleClick && m_displayMode != DisplayMode::Q65)) return false;
  auto const *mouse = static_cast<QMouseEvent *>(event);
  if (mouse->button() != Qt::LeftButton) return false;
  auto const cursor = list->cursorForPosition(mouse->pos());
  auto const text = cursor.block().text();
  if (text.isEmpty() || mouse->pos().y() > list->cursorRect(cursor).bottom()) return false;
  if (m_displayMode == DisplayMode::Fox) emit queueActiveWindowHound(text);
  else {
    // A redraw can put a different station under the pointer between clicks.
    if (doubleClick && text != pressedRow) return false;
    if (!doubleClick && m_displayMode == DisplayMode::Q65) m_pressedQ65Row = text;
    int const number = text.left(2).toInt();
    emit callSandP(mouse->modifiers().testFlag(Qt::ControlModifier) ? -number : number, doubleClick);
  }
  return false;
}

void ActiveStations::setClickOK(bool b)
{
  m_clickOK=b;
  updateHover ();
}

// Highlight the whole row under the pointer while a click there would call it.
void ActiveStations::updateHover ()
{
  auto * list = ui->RecentStationsPlainTextEdit;
  QList<QTextEdit::ExtraSelection> marks;
  if (m_hovering && m_clickOK)
    {
      auto const cursor = list->cursorForPosition (m_hoverPos);
      if (!cursor.block ().text ().isEmpty () && m_hoverPos.y () <= list->cursorRect (cursor).bottom ())
        {
          QTextEdit::ExtraSelection mark;
          mark.cursor = cursor;
          mark.cursor.clearSelection ();
          // The Active group: a floating window that has not got the focus
          // would otherwise mark the row in a barely visible gray.
          auto const palette = list->palette ();
          auto colour = palette.color (QPalette::Active, QPalette::Highlight);
          if (Theme::systemContrast ())
            {
              auto const system = Theme::systemColors (QPalette::Highlight, QPalette::HighlightedText);
              colour = system.background;
              mark.format.setForeground (system.foreground);
            }
          else if (Theme::nightRendering ())
            {
              // Red text on a translucent red is hard to read: invert instead.
              mark.format.setForeground (palette.color (QPalette::Active, QPalette::HighlightedText));
            }
          else
            {
              colour.setAlpha (90);
            }
          mark.format.setBackground (colour);
          mark.format.setProperty (QTextFormat::FullWidthSelection, true);
          marks << mark;
        }
    }
  list->setExtraSelections (marks);
  list->viewport ()->setCursor (marks.isEmpty () ? Qt::IBeamCursor : Qt::PointingHandCursor);
}

void ActiveStations::erase()
{
  ui->RecentStationsPlainTextEdit->clear();
  updateHover ();
}

bool ActiveStations::readyOnly()
{
  return m_displayMode == DisplayMode::Standard && m_callRoster
           ? m_callRoster->readyOnly ()
           : ui->cbReadyOnly->isChecked();
}

void ActiveStations::on_cbReadyOnly_toggled(bool b)
{
  m_bReadyOnly=b;
  emit activeStationsDisplay();
}

bool ActiveStations::wantedOnly()
{
  return m_displayMode == DisplayMode::Standard && m_callRoster
           ? m_callRoster->hideWorkedOnBand ()
           : ui->cbWantedOnly->isChecked();
}

void ActiveStations::on_cbWantedOnly_toggled(bool b)
{
  m_bWantedOnly=b;
  emit activeStationsDisplay();
}

QSet<QDate> ActiveStations::wantedDays() const
{
  return ui->cbWantedDays->isChecked () ? m_wantedDays : QSet<QDate> {};
}

void ActiveStations::wantedDaysChanged()
{
  showWantedDays ();
  emit activeStationsDisplay();
  emit wantedDaysEdited();
}

// The day button's text and tooltip: how many days are chosen, and which.
void ActiveStations::showWantedDays()
{
  auto const n = m_wantedDays.size ();
  ui->pbWantedDays->setText (n == 0 ? tr ("Choose days …") : n == 1 ? tr ("1 day") : tr ("%1 days").arg (n));
  ui->pbWantedDays->setToolTip (tr ("Days (UTC) whose QSOs count as worked: %1. Click to change.")
                                .arg (daysText (m_wantedDays)));
  ui->pbWantedDays->setEnabled (ui->cbWantedDays->isChecked ());
}

// A month calendar under the day button: clicking a day adds it to or
// removes it from the chosen days, at once.
void ActiveStations::chooseWantedDays()
{
  DaysCalendar::show (ui->pbWantedDays, &m_wantedDays, [this] {
      showWantedDays ();
      emit activeStationsDisplay ();
      emit wantedDaysEdited ();
    }, tr ("No days chosen: every QSO counts."));
}

QSet<QDate> ActiveStations::chosenDays() const
{
  return m_wantedDays;
}

bool ActiveStations::wantedDaysOn() const
{
  return ui->cbWantedDays->isChecked ();
}

void ActiveStations::setWantedDays(bool on, QSet<QDate> const& days)
{
  if (on == ui->cbWantedDays->isChecked () && days == m_wantedDays) return;
  m_wantedDays = days;
  {
    QSignalBlocker block {ui->cbWantedDays};
    ui->cbWantedDays->setChecked (on);
  }
  showWantedDays ();
  // the days matter to the Q65 list only; the other views have no such box and are not redrawn for them
  if (DisplayMode::Q65 == m_displayMode) emit activeStationsDisplay();
}

void ActiveStations::setRate(int n)
{
  ui->rate->setText(QString::number(n));
  if (m_callRoster) m_callRoster->setRate (n);
}

void ActiveStations::setScore(int n)
{
  ui->score->setText(QLocale(QLocale::English).toString(n));
  if (m_callRoster) m_callRoster->setScore (n);
}

void ActiveStations::setBandChanges(int n)
{
  Theme::setState (ui->bandChanges, n >= 8 ? Theme::State::Error : Theme::State::Normal);
  ui->bandChanges->setText(QString::number(n));
  if (m_callRoster) m_callRoster->setBandChanges (n);
}

void ActiveStations::setArrlDigiMode (bool enabled)
{
  if (m_callRoster) m_callRoster->setArrlDigiMode (enabled);
}

void ActiveStations::setStationContext (QString const& myCall, QString const& myGrid,
                                        QString const& band, QString const& mode, bool arrlDigi)
{
  if (m_callRoster) m_callRoster->setStationContext (myCall, myGrid, band, mode, arrlDigi);
}

void ActiveStations::setBandLookup (std::function<QString (quint64)> lookup)
{
  if (m_callRoster) m_callRoster->setBandLookup (std::move (lookup));
}

void ActiveStations::setMqttShare (HeardByMqttShare * share)
{
  if (m_callRoster) m_callRoster->setMqttShare (share);
}

void ActiveStations::saveSettings ()
{
  write_settings ();
  if (m_callRoster) m_callRoster->saveSettings ();
}
