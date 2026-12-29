// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CALL_ROSTER_SPOT_DIALOG_HPP_
#define CALL_ROSTER_SPOT_DIALOG_HPP_

#include <QDialog>
#include <QString>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QToolButton;
class QWidget;

class CallRosterSpotDialog final : public QDialog
{
  Q_OBJECT

public:
  enum class Mode
  {
    Consent,
    Settings
  };

  struct State
  {
    bool enabled {false};
    QString host;
    quint16 port {1884};
    QString defaultHost;
    quint16 defaultPort {1884};
    QString myCall;
    QString statusSummary;
    QString statusDetail;
  };

  explicit CallRosterSpotDialog (Mode mode, State const& state, QWidget * parent = nullptr);

  bool spotsEnabled () const;
  QString host () const;
  quint16 port () const;

private:
  void updateExplanation ();
  void setAdvancedVisible (bool visible);

  Mode mode_;
  QString defaultHost_;
  quint16 defaultPort_ {1884};
  QString myCall_;

  QCheckBox * enableCheckBox_ {nullptr};
  QLabel * explanationLabel_ {nullptr};
  QToolButton * advancedToggle_ {nullptr};
  QWidget * advancedSection_ {nullptr};
  QLineEdit * hostEdit_ {nullptr};
  QSpinBox * portSpinBox_ {nullptr};
  QPushButton * resetButton_ {nullptr};
};

#endif // CALL_ROSTER_SPOT_DIALOG_HPP_
