#include "astro.h"
#include "WindowGeometryGuard.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QKeyEvent>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>

#include "AstroController.hpp"
#include "ui_astro.h"
#include "moc_astro.cpp"

Astro::Astro (QSettings * settings, AstroController& controller, QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , controller_ {controller}
  , ui_ {new Ui::Astro}
{
  ui_->setupUi (this);
  if (isWindow ()) setWindowFlags (Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Astronomical Data"));
  if (isWindow ())
    {
      setBackgroundRole (QPalette::Base);
      setAutoFillBackground (true);
    }
  else
    {
      parent->installEventFilter (this);
      // Avoid accidental spinbox edits while scrolling a docked or shrunk panel.
      for (auto * box : findChildren<QAbstractSpinBox *> ())
        {
          box->setFocusPolicy (Qt::StrongFocus);
          box->installEventFilter (this);
        }
    }
  ui_->sbSked_kHz->setAccessibleName (tr ("Sked frequency (kHz)"));
  ui_->sbibShift->setAccessibleName (tr ("Transmit shift (MHz)"));
  ui_->cbEnableShift->setAccessibleName (tr ("Enable transmit shift"));
  ui_->sbRIT->setAccessibleName (tr ("Receiver incremental tuning (Hz)"));
  ui_->cbDither->setAccessibleName (tr ("Echo dither"));
  ui_->cbLockSkedFreq->setAccessibleName (tr ("Lock sked frequency"));
  ui_->cbDopplerTracking->setToolTip (tr ("Tracking continues when this window is closed. "
                                         "Uncheck here or use the status bar to stop tracking."));
  ui_->cbKeepAboveMainWindow->hide ();
  for (auto * box : {ui_->cbDopplerTracking, ui_->cbKeepAboveMainWindow,
                     ui_->cbEnableShift, ui_->cbDither, ui_->cbLockSkedFreq})
    box->setFocusPolicy (Qt::StrongFocus);

  doppler_buttons_ = {ui_->rbNoDoppler, ui_->rbFullTrack, ui_->rbConstFreqOnMoon,
                      ui_->rbOwnEcho, ui_->rbOnDxEcho, ui_->rbCallDx};
  sync_tracking_controls ();
  ui_->sbibShift->setValue (controller_.shift_mhz ());
  ui_->cbEnableShift->setChecked (controller_.shift_enabled ());
  ui_->cbLockSkedFreq->setChecked (controller_.sked_locked ());
  ui_->cbDither->setChecked (controller_.dither ());
  ui_->sbRIT->setValue (controller_.rit ());
  sync_ephemeris ();
  sync_nominal_frequency ();
  sync_sked_frequency ();
  if (isWindow ())
    move (settings_->value ("Astro/window/pos", pos ()).toPoint ());

  connect (ui_->cbDopplerTracking, &QCheckBox::toggled, &controller_, &AstroController::set_tracking_selected);
  connect (ui_->cbKeepAboveMainWindow, &QCheckBox::toggled, this, &Astro::keepAboveMainWindowToggled);
  auto const select_method = [this] (int method) {
    controller_.set_doppler_method (method == 0 && controller_.shift_enabled () ? 10 : method);
  };
  for (int method = 0; method < int (doppler_buttons_.size ()); ++method)
    connect (doppler_buttons_[method], &QRadioButton::toggled, this, [select_method, method] (bool checked) {
      if (checked) select_method (method);
    });
  // Clicking None again applies a change to the transmit-shift Enable control.
  connect (ui_->rbNoDoppler, &QRadioButton::clicked, this, [select_method] { select_method (0); });
  connect (ui_->cbEnableShift, &QCheckBox::toggled, &controller_, &AstroController::set_shift_enabled);
  connect (ui_->sbibShift, qOverload<int> (&QSpinBox::valueChanged), &controller_, &AstroController::set_shift_mhz);
  connect (ui_->cbLockSkedFreq, &QCheckBox::toggled, &controller_, &AstroController::set_sked_locked);
  connect (ui_->cbDither, &QCheckBox::toggled, &controller_, &AstroController::set_dither);
  connect (ui_->sbRIT, qOverload<int> (&QSpinBox::valueChanged), &controller_, &AstroController::set_rit);
  connect (&controller_, &AstroController::tracking_update, this, &Astro::sync_tracking_controls);
  connect (&controller_, &AstroController::ephemeris_updated, this, &Astro::sync_ephemeris);
  connect (&controller_, &AstroController::nominal_frequency_changed, this, &Astro::sync_nominal_frequency);
  connect (&controller_, &AstroController::sked_frequency_changed, this, &Astro::sync_sked_frequency);
}

Astro::~Astro () = default;

void Astro::sync_tracking_controls ()
{
  auto const selected = controller_.tracking_selected ();
  QSignalBlocker const block {ui_->cbDopplerTracking};
  ui_->cbDopplerTracking->setChecked (selected);
  ui_->doppler_widget->setVisible (selected);
  arrangeControls ();
  auto const method = controller_.DopplerMethod () == 10 ? 0 : controller_.DopplerMethod ();
  if (method >= 0 && method < int (doppler_buttons_.size ()))
    {
      auto * button = doppler_buttons_[method];
      QSignalBlocker const block_button {button};
      button->setChecked (true);
    }
  for (auto * button : doppler_buttons_)
    button->setFocusPolicy (button->isChecked () ? Qt::StrongFocus : Qt::ClickFocus);
}

void Astro::sync_ephemeris ()
{
  ui_->text_label->setText (controller_.ephemeris_text ());
  ui_->sbRIT->setEnabled (controller_.rit_enabled ());
}

void Astro::sync_nominal_frequency ()
{
  ui_->sked_frequency_label->setText (Radio::pretty_frequency_MHz_string (controller_.nominal_rx ()));
  ui_->sked_tx_frequency_label->setText (controller_.nominal_tx_shifted ()
                                        ? QString {"N/A Tx Shift!"}
                                        : Radio::pretty_frequency_MHz_string (controller_.nominal_tx ()));
}

void Astro::sync_sked_frequency ()
{
  auto const mhz = controller_.sked_frequency ();
  ui_->sbSked_kHz->setValue (qRound (1000 * (mhz - int (mhz))));
}

void Astro::on_pbSet_clicked ()
{
  if (ui_->pbSet->hasFocus ())
    Q_EMIT skedFreq (int (controller_.sked_frequency ()) + 0.001 * ui_->sbSked_kHz->value ());
}

void Astro::save_position ()
{
  if (isWindow ()) settings_->setValue ("Astro/window/pos", pos ());
}

void Astro::hideEvent (QHideEvent * event)
{
  save_position ();
  QWidget::hideEvent (event);
}

void Astro::closeEvent (QCloseEvent * event)
{
  QWidget::closeEvent (event);
  Q_EMIT closed ();
}

void Astro::keyPressEvent (QKeyEvent * event)
{
  if (isWindow () && event->matches (QKeySequence::Cancel))
    {
      event->accept ();
      close ();
    }
  else QWidget::keyPressEvent (event);
}

void Astro::showEvent (QShowEvent * event)
{
  QWidget::showEvent (event);
  arrangeControls ();
  if (isWindow ()) WindowGeometryGuard::ensureReachable (*this);
}

void Astro::resizeEvent (QResizeEvent * event)
{
  QWidget::resizeEvent (event);
  if (isWindow () && isVisible ()) WindowGeometryGuard::ensureReachable (*this);
}

bool Astro::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == parentWidget () && event->type () == QEvent::Resize)
    arrangeControls ();
  else if (event->type () == QEvent::Wheel)
    {
      if (auto * widget = qobject_cast<QWidget *> (watched))
        {
          auto const * focus = QApplication::focusWidget ();
          if (!focus || (focus != widget && !widget->isAncestorOf (focus)))
            {
              event->ignore ();
              return true;
            }
        }
    }
  return QWidget::eventFilter (watched, event);
}

QSize Astro::sideBySideSizeHint () const
{
  auto const data = ui_->verticalLayout_3->sizeHint ();
  auto const controls = ui_->doppler_widget->sizeHint ();
  auto const * grid = ui_->gridLayout;
  auto const margins = grid->contentsMargins ();
  return {data.width () + grid->horizontalSpacing () + controls.width () + margins.left () + margins.right (),
          qMax (data.height (), controls.height ()) + margins.top () + margins.bottom ()};
}

void Astro::setKeepAboveMainWindowVisible (bool visible)
{
  if (ui_->cbKeepAboveMainWindow->isHidden () != visible) return;
  ui_->cbKeepAboveMainWindow->setVisible (visible);
  arrangeControls ();
}

void Astro::setKeepAboveMainWindow (bool enabled)
{
  QSignalBlocker const block {ui_->cbKeepAboveMainWindow};
  ui_->cbKeepAboveMainWindow->setChecked (enabled);
}

void Astro::arrangeControls ()
{
  if (isWindow ()) return;
  auto * grid = ui_->gridLayout;
  auto const sideBySide = sideBySideSizeHint ();
  auto available = parentWidget ()->size ();
  // Stacking adds a scrollbar that can itself prevent returning to two columns.
  if (auto * scroll = qobject_cast<QScrollArea *> (parentWidget ()->parentWidget ()))
    if (scroll->maximumViewportSize ().height () >= sideBySide.height ())
      available = scroll->maximumViewportSize ();
  bool const stack = available.width () < sideBySide.width ();
  if (stack != bool (grid->itemAtPosition (1, 0)))
    grid->addWidget (ui_->doppler_widget, stack ? 1 : 0, stack ? 0 : 1);
}
