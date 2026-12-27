// -*- Mode: C++ -*-
#ifndef ARRL_DIGI_H_
#define ARRL_DIGI_H_

#include <QWidget>
#include <QMap>
#include <QDate>
#include <QSet>

#include <functional>

#include "models/CallRosterModel.hpp"

class QKeyEvent;
class QSettings;
class QFont;
class QStackedWidget;
class CallRosterWidget;
class HeardByMqttShare;

namespace Ui {
  class ActiveStations;
}

class ActiveStations
  : public QWidget
{
  Q_OBJECT

public:
  enum class DisplayMode { Standard, Q65, Q65Pileup, Fox };

  explicit ActiveStations(QSettings *, QFont const&, QWidget * parent = nullptr,
                          CallRosterModel * rosterModel = nullptr);
  ~ActiveStations();
  void displayRecentStations(DisplayMode, QString const&);
  void setupUi(DisplayMode);
  bool showingRoster () const { return m_displayMode == DisplayMode::Standard; }
  void focusStationList ();
  void changeFont (QFont const&);
  void refreshThemeColors ();
  int  maxRecent();
  int  maxAge();
  void setClickOK(bool b);
  void erase();
  bool readyOnly();
  bool wantedOnly();
  // Days (UTC) whose QSOs count as worked for #, Wanted only and QSOs (Q65
  // list); empty (= every QSO counts) when the "on days" box is not checked.
  QSet<QDate> wantedDays() const;
  // The chosen days themselves, whether or not "on days" is checked (the
  // ARRL EME Cabrillo dialog's first suggestion; it keeps its own after).
  QSet<QDate> chosenDays() const;
  // Whether the "on days" box is checked.
  bool wantedDaysOn() const;
  // Set the box and the days from outside (LiveCQView shares them); wantedDaysEdited () is not emitted
  // for it, and the display is redrawn only in the Q65 view.
  void setWantedDays(bool on, QSet<QDate> const& days);
  // The box or the days were changed in this window.
  Q_SIGNAL void wantedDaysEdited();
  Q_SIGNAL void callSandP(int nline, bool doubleClick);
  void setRate(int n);
  void setScore(int n);
  void setBandChanges(int n);
  void clearStations();
  void addLine(QString);

  // Modern Call Roster (DisplayMode::Standard) API
  void setArrlDigiMode (bool enabled);
  void setStationContext (QString const& myCall, QString const& myGrid,
                          QString const& band, QString const& mode, bool arrlDigi);
  void setBandLookup (std::function<QString (quint64)> lookup);
  void setMqttShare (HeardByMqttShare * share);
  void saveSettings ();
  CallRosterWidget * callRoster () const { return m_callRoster; }
  Q_SIGNAL void callRosterCallRequested (QString const& call, quint64 decodeId, Qt::KeyboardModifiers modifiers);

  bool m_clickOK=false;
  bool m_bReadyOnly;
  bool m_bWantedOnly;

protected:
  void keyPressEvent (QKeyEvent * event) override;

private:
  bool eventFilter(QObject *, QEvent *) override;
  void read_settings ();
  void write_settings ();
  void applyLineFormatting ();
  void updateHover ();          // mark the row a click would act on
  void fitStationHeader ();
  Q_SIGNAL void activeStationsDisplay();
  Q_SIGNAL void queueActiveWindowHound(QString text);

  Q_SLOT void on_cbReadyOnly_toggled(bool b);
  Q_SLOT void on_cbWantedOnly_toggled(bool b);
  Q_SLOT void wantedDaysChanged();
  void chooseWantedDays();
  void showWantedDays();

  QSet<QDate> m_wantedDays;                     // chosen days, kept while unchecked

  QString m_pressedQ65Row;
  QPoint m_hoverPos;            // pointer position in the station list
  bool m_hovering = false;
  DisplayMode m_displayMode = DisplayMode::Standard;
  QSettings * settings_;
  QString m_textbuffer="";                      // F/H mode band decodes
  QMap<int, QString> m_decodes_by_frequency;    // store decodes for F/H band awareness by frequency

  QStackedWidget * m_stack {nullptr};
  CallRosterWidget * m_callRoster {nullptr};
  QWidget * m_legacyPage {nullptr};
  QScopedPointer<Ui::ActiveStations> ui;
};

#endif
