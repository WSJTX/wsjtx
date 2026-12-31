#ifndef WSJTX_THEME_HPP
#define WSJTX_THEME_HPP

#include <QObject>
#include <QFont>
#include <QFileDialog>
#include <QPalette>
#include <QProgressBar>
#include <QString>
#include <QVector>
#include <QVariant>

#include <memory>
#include <optional>

class QApplication;
class QStyle;
class SystemAppearance;
class QWidget;

struct StateColors
{
  QColor background;
  QColor foreground;
};

class Theme : public QObject
{
  Q_OBJECT

public:
  enum class Id {Light, Dark, ColorblindSafe, NightRed, Count};

  enum class State
  {
    Normal,
    Idle,
    Active,
    Warning,
    Error,
    Transmit,
    Inhibited,
    Waiting,
    Information,
    FreeText,
    Replay,
    Filtered,
    Readout,
    OutOfBand,
    Armed,
    TransmitProgress,
    ReceiveProgress,
    Finishing,
    InvalidInput,
    Count
  };

  enum class Text
  {
    Separator,
    Queued,
    Transmitted,
    Qsy,
    Hound,
    Match,
    GridMatch,
    Whitelist,
    Worked,
    Ignored,
    Blocked,
    Territory,
    DxCall,
    DxGrid,
    Count
  };

  struct TextStyle
  {
    StateColors authored;
    std::optional<Text> role {};
    std::optional<StateColors> colorblind {};
    std::optional<Text> night_role {};
  };

  static StateColors renderText (TextStyle const&);
  static QVariant saveTextStyle (TextStyle const&);
  static TextStyle readTextStyle (QVariant const&);
  static StateColors textColors (Text);
  static StateColors textColors (Text, Id);
  static StateColors textColors (Text, StateColors const& overrides);
  static double contrastRatio (QColor const&, QColor const&);
  static QColor contrastingText (QColor const& background);
  static QColor effectiveForeground (QColor const& background, QColor const& foreground);

  struct ContrastPair
  {
    QString name;
    StateColors colors;
  };

  static QVector<ContrastPair> contrastPairs (Id);
  static Id activeId ();
  static bool darkChrome ();
  static bool systemContrast ();
  static StateColors systemColors (QPalette::ColorRole background, QPalette::ColorRole foreground);
  static bool nightRendering ();
  static QFileDialog::Options fileDialogOptions (QFileDialog::Options = {});
  static bool usesFusionStyling ();
  static QString baseStyleName ();
  static State idleAutoButtonState ();
  static StateColors colors (State);
  static StateColors progressTrackColors (State);
  static StateColors colors (State, Id);
  static void setState (QWidget *, State);
  static void setMode (QWidget *, QString const& mode);
  explicit Theme (QApplication&);
  ~Theme () override;
  bool suppressStartupArtwork (std::optional<Id>);
  Q_SIGNAL void systemAppearanceChanged ();
  bool hasExternalStyleSheet () const {return !external_sheet_.isEmpty ();}
  void apply (std::optional<Id> requested, QFont const&);

private:
#ifdef Q_OS_WIN
  bool eventFilter (QObject *, QEvent *) override;
  void applyNativeChrome (QWidget *, bool reset = false) const;
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  void setWindowsColorScheme (std::optional<Qt::ColorScheme>);
#endif
#endif
  Id resolveSystemTheme ();
  QApplication& app_;
  std::unique_ptr<SystemAppearance> system_;
  QString external_sheet_;
  bool bundled_dark_sheet_ {};
  QString native_style_;
  bool startup_dark_ {};
  bool follow_system_ {};
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  std::optional<Qt::ColorScheme> windows_color_scheme_ {};
  bool updating_windows_color_scheme_ {};
#endif
  QString light_style_;
  QPalette light_palette_;
};

class ThemeProgressBar final : public QProgressBar
{
public:
  explicit ThemeProgressBar (Theme const&);
  void setTransmitProgress (bool);

protected:
  void paintEvent (QPaintEvent *) override;

private:
  QStyle * period_style_ {};
  bool transmit_progress_ {};
};

#endif
