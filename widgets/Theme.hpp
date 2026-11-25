#ifndef WSJTX_THEME_HPP
#define WSJTX_THEME_HPP

#include <QObject>
#include <QFont>
#include <QPalette>
#include <QString>
#include <QVector>

#include <optional>

class QApplication;
class QWidget;

class Theme : public QObject
{
public:
  enum class Id {Light, Dark, Count};

  static Id activeId ();
  static bool darkChrome ();
  static bool usesFusionStyling ();
  static double contrastRatio (QColor const&, QColor const&);
  explicit Theme (QApplication&);
  bool hasExternalStyleSheet () const {return !external_sheet_.isEmpty ();}
  void apply (Id, QFont const&);

private:
#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
  bool eventFilter (QObject *, QEvent *) override;
  void applyNativeChrome (QWidget *) const;
#endif
  QApplication& app_;
  QString external_sheet_;
  QString light_style_;
  QPalette light_palette_;
};

#endif
