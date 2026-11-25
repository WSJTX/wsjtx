#include "Theme.hpp"

#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFont>
#include <QStyle>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cmath>

#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#endif

#include "qt_helpers.hpp"

#ifdef Q_OS_MAC
#include "Darwin/NativeAppearance.hpp"
#endif

namespace
{
  using Id = Theme::Id;

  template<typename Enum>
  constexpr auto index (Enum value) {return static_cast<unsigned> (value);}

  struct PaletteTokens
  {
    QColor window, base, control, midlight, light, mid, shadow;
    QColor text, muted_text, bright_text;
    QColor highlight, highlight_text, inactive_highlight, disabled_highlight, disabled_highlight_text, link_visited;
  };

  struct ThemeSpec
  {
    bool dark_chrome;
    bool uses_fusion_style;
    std::optional<PaletteTokens> palette;
    QColor decode_heading_background;
    QColor decode_heading_foreground;
  };

  ThemeSpec const light_theme {
    false, false, std::nullopt, QColor {"#aaaaaa"}, Qt::black
  };

  ThemeSpec const dark_theme = [] {
    QColor const window {"#202020"};
    QColor const base {"#181818"};
    QColor const control {"#2a2a2a"};
    QColor const text {"#e8e8e8"};
    QColor const midlight {"#383838"};
    return ThemeSpec {
      true, true,
      PaletteTokens {
        window, base, control, midlight, QColor {"#454545"}, QColor {"#616161"}, QColor {"#101010"},
        text, QColor {"#a6a6a6"}, Qt::white,
        QColor {"#69aaf5"}, base, QColor {"#91a8bf"}, QColor {"#414141"}, text, QColor {"#c5a6ee"},
      },
      midlight, text
    };
  } ();

  std::array const theme_specs {&light_theme, &dark_theme};
  static_assert (theme_specs.size () == index (Id::Count));

  Id active_id {Id::Light};

  ThemeSpec const& spec_for (Id id) {return *theme_specs[index (id)];}

  double luminance (QColor const& color)
  {
    auto const linear = [] (double channel) {
      return channel <= 0.04045 ? channel / 12.92 : std::pow ((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear (color.redF ()) + 0.7152 * linear (color.greenF ()) + 0.0722 * linear (color.blueF ());
  }

  QPalette make_palette (PaletteTokens const& tokens)
  {
    QPalette palette;
    palette.setColor (QPalette::Window, tokens.window);
    palette.setColor (QPalette::WindowText, tokens.text);
    palette.setColor (QPalette::Base, tokens.base);
    palette.setColor (QPalette::AlternateBase, tokens.window);
    palette.setColor (QPalette::Text, tokens.text);
    palette.setColor (QPalette::Button, tokens.control);
    palette.setColor (QPalette::ButtonText, tokens.text);
    palette.setColor (QPalette::ToolTipBase, tokens.control);
    palette.setColor (QPalette::ToolTipText, tokens.text);
    palette.setColor (QPalette::Light, tokens.light);
    palette.setColor (QPalette::Midlight, tokens.midlight);
    palette.setColor (QPalette::Mid, tokens.mid);
    palette.setColor (QPalette::Dark, tokens.base);
    palette.setColor (QPalette::Shadow, tokens.shadow);
    palette.setColor (QPalette::BrightText, tokens.bright_text);
    palette.setColor (QPalette::Highlight, tokens.highlight);
    palette.setColor (QPalette::HighlightedText, tokens.highlight_text);
    palette.setColor (QPalette::Inactive, QPalette::Highlight, tokens.inactive_highlight);
    palette.setColor (QPalette::Disabled, QPalette::Highlight, tokens.disabled_highlight);
    palette.setColor (QPalette::Disabled, QPalette::HighlightedText, tokens.disabled_highlight_text);
    palette.setColor (QPalette::Link, tokens.highlight);
    palette.setColor (QPalette::LinkVisited, tokens.link_visited);
#if QT_VERSION >= QT_VERSION_CHECK (5, 12, 0)
    palette.setColor (QPalette::PlaceholderText, tokens.muted_text);
#endif
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
      palette.setColor (QPalette::Disabled, role, tokens.muted_text);
    return palette;
  }

  QString style_sheet (ThemeSpec const& spec, QFont const& font)
  {
    return main_window_style_sheet (spec.uses_fusion_style, font)
      + QStringLiteral ("\nQLabel#lh_decodes_headings_label, QLabel#rh_decodes_headings_label "
                        "{background-color: %1; color: %2;}")
          .arg (spec.decode_heading_background.name (), spec.decode_heading_foreground.name ());
  }
}

Theme::Id Theme::activeId () {return active_id;}

bool Theme::darkChrome () {return spec_for (activeId ()).dark_chrome;}

bool Theme::usesFusionStyling () {return spec_for (activeId ()).uses_fusion_style;}

double Theme::contrastRatio (QColor const& first, QColor const& second)
{
  auto const a = luminance (first);
  auto const b = luminance (second);
  return (std::max (a, b) + 0.05) / (std::min (a, b) + 0.05);
}

Theme::Theme (QApplication& app)
  : app_ {app}
  , external_sheet_ {app.styleSheet ()}
{
  // QApplication's file stylesheet has a literal prefix, followed by a Qt file path.
  QString const prefix {QStringLiteral ("file:///")};
  if (external_sheet_.startsWith (prefix))
    {
      auto const path = external_sheet_.mid (prefix.size ());
      if (QDir::isRelativePath (path))
        {
          external_sheet_ = prefix + QDir::current ().absoluteFilePath (path);
        }
    }

  // Read the underlying style's name before the stylesheet wraps it.
  if (!external_sheet_.isEmpty ()) app_.setStyleSheet ({});
#ifdef Q_OS_MAC
  // Capture the native light palette even when the desktop starts in Dark Aqua.
  if (app_.platformName () == QStringLiteral ("cocoa")) setMacApplicationAppearance (false);
#endif
  light_style_ = app_.style ()->objectName ();
  light_palette_ = app_.palette ();
  if (luminance (light_palette_.color (QPalette::WindowText)) > luminance (light_palette_.color (QPalette::Window)))
    {
      light_style_ = QStringLiteral ("Fusion");
      light_palette_ = QPalette {QColor {"#efefef"}};
    }
  // A partially resolved palette would inherit unspecified roles from dark mode.
  for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
    {
      for (auto index = 0; index < QPalette::NColorRoles; ++index)
        {
          auto const role = static_cast<QPalette::ColorRole> (index);
          light_palette_.setBrush (group, role, light_palette_.brush (group, role));
        }
    }
  if (!external_sheet_.isEmpty ()) app_.setStyleSheet (external_sheet_);
#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
  if (app_.platformName () == QStringLiteral ("windows")) app_.installEventFilter (this);
#endif
}

void Theme::apply (Id id, QFont const& font)
{
  auto const changed = id != activeId ();
  active_id = id;
  auto const& spec = spec_for (id);
#ifdef Q_OS_MAC
  if (app_.platformName () == QStringLiteral ("cocoa")) setMacApplicationAppearance (spec.dark_chrome);
#endif
  auto const reset_native_palette = !spec.palette && app_.palette () != light_palette_;
  if (changed || reset_native_palette)
    {
      app_.setStyle (spec.uses_fusion_style ? QStringLiteral ("Fusion") : light_style_);
      app_.setPalette (spec.palette ? make_palette (*spec.palette) : light_palette_);
    }
  if (app_.font () != font) app_.setFont (font);
  auto const sheet = external_sheet_.isEmpty () ? style_sheet (spec, font) : external_sheet_;
  if (app_.styleSheet () != sheet) app_.setStyleSheet (sheet);
#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
  if (changed && app_.platformName () == QStringLiteral ("windows"))
    {
      for (auto * widget : app_.topLevelWidgets ()) applyNativeChrome (widget);
    }
#endif
}

#if defined (Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK (6, 4, 0)
bool Theme::eventFilter (QObject * watched, QEvent * event)
{
  if (event->type () == QEvent::Show || event->type () == QEvent::WinIdChange)
    {
      if (auto * widget = qobject_cast<QWidget *> (watched)) applyNativeChrome (widget);
    }
  return false;
}

void Theme::applyNativeChrome (QWidget * widget) const
{
  if (!widget->isWindow () || widget->windowFlags ().testFlag (Qt::FramelessWindowHint)
      || widget->windowType () == Qt::Popup || widget->windowType () == Qt::ToolTip)
    {
      return;
    }
  auto const hwnd = reinterpret_cast<HWND> (widget->internalWinId ());
  if (!hwnd) return;

  // Older Windows SDK headers omit the caption theming attributes.
  DWORD constexpr immersive_dark_mode = 20;
  DWORD constexpr caption_color = 35;
  DWORD constexpr caption_text_color = 36;
  COLORREF constexpr system_color = 0xffffffff;
  auto const dark = darkChrome ();
  BOOL const immersive = dark ? TRUE : FALSE;
  DwmSetWindowAttribute (hwnd, immersive_dark_mode, &immersive, sizeof immersive);

  auto const captionColor = [this, dark] (QPalette::ColorRole role) -> COLORREF {
    if (!dark) return system_color;
    auto const color = app_.palette ().color (QPalette::Active, role);
    return RGB (color.red (), color.green (), color.blue ());
  };
  auto const background = captionColor (QPalette::Window);
  auto const foreground = captionColor (QPalette::WindowText);
  DwmSetWindowAttribute (hwnd, caption_color, &background, sizeof background);
  DwmSetWindowAttribute (hwnd, caption_text_color, &foreground, sizeof foreground);
}
#endif
