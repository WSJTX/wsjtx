#ifndef COLORHIGHLIGHTING_H_
#define COLORHIGHLIGHTING_H_

#include <QWidget>
#include <QScopedPointer>

class QSettings;
class DecodeHighlightingModel;

namespace Ui {
  class ColorHighlighting;
}

class ColorHighlighting final
: public QWidget
{
  Q_OBJECT;

 public:
  explicit ColorHighlighting(QSettings *, DecodeHighlightingModel const&, QWidget * parent = nullptr);
  ~ColorHighlighting ();

  Q_SLOT void set_items (DecodeHighlightingModel const&);

 private:
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;
  void read_settings ();
  void write_settings ();

  QScopedPointer<Ui::ColorHighlighting> ui;
  QSettings * settings_;
};

#endif
