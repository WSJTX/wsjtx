// SPDX-License-Identifier: GPL-3.0-or-later
#include "CallRosterSpotDialog.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

CallRosterSpotDialog::CallRosterSpotDialog (Mode mode, State const& state, QWidget * parent)
  : QDialog {parent}
  , mode_ {mode}
  , defaultHost_ {state.defaultHost}
  , defaultPort_ {state.defaultPort}
  , myCall_ {state.myCall.trimmed ().toUpper ()}
{
  setObjectName (QStringLiteral ("callRosterSpotDialog"));
  setModal (true);
  setWindowTitle (mode_ == Mode::Consent
                    ? tr ("Enable PSK Reporter Spots")
                    : tr ("PSK Reporter Spot Settings"));

  auto * root = new QVBoxLayout {this};
  root->setSpacing (10);

  if (mode_ == Mode::Settings)
    {
      enableCheckBox_ = new QCheckBox {tr ("Receive PSK Reporter spots in Call Roster"), this};
      enableCheckBox_->setObjectName (QStringLiteral ("callRosterSpotEnableCheckBox"));
      enableCheckBox_->setFocusPolicy (Qt::StrongFocus);
      enableCheckBox_->setChecked (state.enabled);
      root->addWidget (enableCheckBox_);

      if (!state.statusSummary.isEmpty ())
        {
          auto * statusFrame = new QFrame {this};
          statusFrame->setFrameShape (QFrame::StyledPanel);
          auto * statusLayout = new QVBoxLayout {statusFrame};
          statusLayout->setContentsMargins (8, 6, 8, 6);
          statusLayout->setSpacing (2);

          auto * summaryLabel = new QLabel {tr ("Status: %1").arg (state.statusSummary), statusFrame};
          summaryLabel->setObjectName (QStringLiteral ("callRosterSpotDialogStatus"));
          summaryLabel->setWordWrap (true);
          summaryLabel->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
          statusLayout->addWidget (summaryLabel);

          if (!state.statusDetail.isEmpty ())
            {
              auto * detailLabel = new QLabel {state.statusDetail, statusFrame};
              detailLabel->setObjectName (QStringLiteral ("callRosterSpotDialogDetail"));
              detailLabel->setWordWrap (true);
              detailLabel->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
              statusLayout->addWidget (detailLabel);
            }
          root->addWidget (statusFrame);
        }
    }

  explanationLabel_ = new QLabel {this};
  explanationLabel_->setObjectName (QStringLiteral ("callRosterSpotExplanation"));
  explanationLabel_->setWordWrap (true);
  explanationLabel_->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  root->addWidget (explanationLabel_);

  auto * noteLabel = new QLabel {
    tr ("A blank Spot cell means no recent report—not all stations upload to PSK Reporter. "
        "Receiving spots here is separate from uploading your own decodes in Settings → Reporting."),
    this};
  noteLabel->setWordWrap (true);
  root->addWidget (noteLabel);

  auto * creditLabel = new QLabel {
    tr ("Data from <a href=\"https://pskreporter.info/\">PSK Reporter</a> by Philip Gladstone. "
        "Live spots from <a href=\"https://www.mqtt.pskreporter.info/\">mqtt.pskreporter.info</a> "
        "by Tom Fanning M0LTE."),
    this};
  creditLabel->setObjectName (QStringLiteral ("callRosterSpotCreditLabel"));
  creditLabel->setOpenExternalLinks (true);
  creditLabel->setTextInteractionFlags (Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  creditLabel->setFocusPolicy (Qt::StrongFocus);
  creditLabel->setWordWrap (true);
  root->addWidget (creditLabel);

  // Collapsed Advanced server override section
  advancedToggle_ = new QToolButton {this};
  advancedToggle_->setObjectName (QStringLiteral ("callRosterSpotAdvancedToggle"));
  advancedToggle_->setToolButtonStyle (Qt::ToolButtonTextBesideIcon);
  advancedToggle_->setArrowType (Qt::RightArrow);
  advancedToggle_->setText (tr ("Advanced server settings"));
  advancedToggle_->setAccessibleName (tr ("Advanced server settings"));
  advancedToggle_->setCheckable (true);
  advancedToggle_->setChecked (false);
  advancedToggle_->setAutoRaise (true);
  advancedToggle_->setFocusPolicy (Qt::StrongFocus);
  connect (advancedToggle_, &QToolButton::toggled, this, &CallRosterSpotDialog::setAdvancedVisible);
  root->addWidget (advancedToggle_, 0, Qt::AlignLeft);

  advancedSection_ = new QWidget {this};
  advancedSection_->setObjectName (QStringLiteral ("callRosterSpotAdvancedSection"));
  auto * advLayout = new QVBoxLayout {advancedSection_};
  advLayout->setContentsMargins (14, 4, 0, 4);
  advLayout->setSpacing (6);

  auto * form = new QFormLayout;
  form->setFieldGrowthPolicy (QFormLayout::AllNonFixedFieldsGrow);

  auto * hostLabel = new QLabel {tr ("Server:"), advancedSection_};
  hostEdit_ = new QLineEdit {advancedSection_};
  hostEdit_->setObjectName (QStringLiteral ("callRosterSpotHostEdit"));
  hostEdit_->setAccessibleName (tr ("Spot server hostname"));
  hostEdit_->setPlaceholderText (defaultHost_);
  hostEdit_->setText (state.host.trimmed ().isEmpty () ? defaultHost_ : state.host.trimmed ());
  hostLabel->setBuddy (hostEdit_);
  form->addRow (hostLabel, hostEdit_);

  auto * portLabel = new QLabel {tr ("TLS port:"), advancedSection_};
  auto * portRow = new QHBoxLayout;
  portSpinBox_ = new QSpinBox {advancedSection_};
  portSpinBox_->setObjectName (QStringLiteral ("callRosterSpotPortSpinBox"));
  portSpinBox_->setAccessibleName (tr ("Spot server TLS port"));
  portSpinBox_->setRange (1, 65535);
  portSpinBox_->setValue (state.port > 0 ? state.port : defaultPort_);
  portLabel->setBuddy (portSpinBox_);
  portRow->addWidget (portSpinBox_);

  resetButton_ = new QPushButton {tr ("Reset to Default"), advancedSection_};
  resetButton_->setObjectName (QStringLiteral ("callRosterSpotResetButton"));
  resetButton_->setFocusPolicy (Qt::StrongFocus);
  connect (resetButton_, &QPushButton::clicked, this, [this] {
      hostEdit_->setText (defaultHost_);
      portSpinBox_->setValue (defaultPort_);
    });
  portRow->addWidget (resetButton_);
  portRow->addStretch (1);
  form->addRow (portLabel, portRow);

  advLayout->addLayout (form);

  auto * tlsNote = new QLabel {
    tr ("Must be a compatible PSK Reporter MQTT v2 server supporting TLS. "
        "Connections always verify the server certificate and never fall back to another server or plain TCP."),
    advancedSection_};
  tlsNote->setWordWrap (true);
  advLayout->addWidget (tlsNote);

  advancedSection_->setVisible (false);
  root->addWidget (advancedSection_);

  connect (hostEdit_, &QLineEdit::textChanged, this, &CallRosterSpotDialog::updateExplanation);
  updateExplanation ();

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Cancel, this};
  auto * acceptBtn = buttons->addButton (
    mode_ == Mode::Consent ? tr ("Enable Spots") : tr ("OK"),
    QDialogButtonBox::AcceptRole);
  acceptBtn->setObjectName (QStringLiteral ("callRosterSpotAcceptButton"));
  acceptBtn->setDefault (true);
  connect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget (buttons);

  setMinimumWidth (420);
}

bool CallRosterSpotDialog::spotsEnabled () const
{
  return mode_ == Mode::Consent ? true : (enableCheckBox_ && enableCheckBox_->isChecked ());
}

QString CallRosterSpotDialog::host () const
{
  auto const trimmed = hostEdit_ ? hostEdit_->text ().trimmed () : QString {};
  return trimmed.isEmpty () ? defaultHost_ : trimmed;
}

quint16 CallRosterSpotDialog::port () const
{
  return portSpinBox_ ? static_cast<quint16> (portSpinBox_->value ()) : defaultPort_;
}

void CallRosterSpotDialog::updateExplanation ()
{
  auto const activeHost = host ();
  auto const callNote = myCall_.isEmpty ()
    ? tr ("your station callsign (My Call)")
    : tr ("your station callsign (%1)").arg (myCall_);
  explanationLabel_->setText (
    tr ("Shows recent signal reports from stations that heard your transmissions on the current band and mode. "
        "While Active Stations is open, WSJT-X sends %1 over an encrypted connection to %2.")
      .arg (callNote, activeHost));
}

void CallRosterSpotDialog::setAdvancedVisible (bool visible)
{
  advancedSection_->setVisible (visible);
  advancedToggle_->setArrowType (visible ? Qt::DownArrow : Qt::RightArrow);
  adjustSize ();
}
