#ifndef ASTRO_H
#define ASTRO_H

#include <array>

#include <QScopedPointer>
#include <QWidget>

class AstroController;
class QRadioButton;
class QSettings;

namespace Ui {
  class Astro;
}

class Astro final : public QWidget
{
  Q_OBJECT

public:
  explicit Astro (QSettings * settings, AstroController& controller, QWidget * parent = nullptr);
  ~Astro () override;
  void save_position ();
  QSize sideBySideSizeHint () const;
  void setKeepAboveMainWindowVisible (bool visible);
  void setKeepAboveMainWindow (bool enabled);

  Q_SIGNAL void closed ();
  Q_SIGNAL void skedFreq (double freqMHz) const;
  Q_SIGNAL void keepAboveMainWindowToggled (bool enabled);

protected:
  bool eventFilter (QObject *, QEvent *) override;
  void showEvent (QShowEvent *) override;
  void resizeEvent (QResizeEvent *) override;
  void hideEvent (QHideEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;

private:
  Q_SLOT void on_pbSet_clicked ();

  void arrangeControls ();
  void sync_tracking_controls ();
  void sync_ephemeris ();
  void sync_nominal_frequency ();
  void sync_sked_frequency ();

  QSettings * settings_;
  AstroController& controller_;
  QScopedPointer<Ui::Astro> ui_;
  std::array<QRadioButton *, 6> doppler_buttons_;
};

#endif
