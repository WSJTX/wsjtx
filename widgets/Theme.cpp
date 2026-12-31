#include "Theme.hpp"

#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QPainter>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStyleOption>
#include <QTextStream>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cmath>

#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#endif

#include "qt_helpers.hpp"
#include "SystemAppearance.hpp"

#include "moc_Theme.cpp"

#ifdef Q_OS_MACOS
#include "Darwin/NativeAppearance.hpp"
#endif

namespace
{
  using Id = Theme::Id;
  using State = Theme::State;
  using Text = Theme::Text;

  template<typename Enum>
  constexpr auto index (Enum value) {return static_cast<unsigned> (value);}

  struct PaletteTokens
  {
    QColor window, base, control, midlight, light, mid, shadow;
    QColor text, muted_text, bright_text;
    QColor highlight, highlight_text, inactive_highlight, disabled_highlight, disabled_highlight_text, link_visited;
  };

  struct WidgetColors
  {
    StateColors control, success, warning, error, transmit, inhibited, pending;
    StateColors information, free_text, replay, filtered, readout, out_of_band, armed;
    StateColors tx_progress, rx_progress, finishing, invalid_input;
    StateColors rig_recovery, rig_fault, selection, pill_receive, pill_transmit, pill_waiting, decode_heading;
    QColor progress_track;
    std::optional<QColor> progress_track_text {};
  };

  constexpr std::array badge_names {
    "echo", "freqCal", "fst4", "fst4w", "ft4", "ft8", "jt4", "jt9", "jt65", "jtty", "msk144", "q65", "wspr",
  };

  struct ThemeSpec
  {
    bool dark_chrome;
    bool uses_fusion_style;
    State idle_auto_button;
    std::optional<PaletteTokens> palette;
    WidgetColors widgets;
    std::array<StateColors, badge_names.size ()> badges;
    std::array<StateColors, index (Text::Count)> document;
    StateColors manual_highlight {};
  };

  ThemeSpec const light_theme = [] {
    StateColors const control {QColor {"#e1e1e1"}, QColor {"#151515"}};
    StateColors const transmit {QColor {"#e60000"}, Qt::white};
    StateColors const information {QColor {"#66ffff"}, Qt::black};
    StateColors const pill_transmit {QColor {"#ff6666"}, Qt::black};
    QColor const progress_text {"#161616"};
    return ThemeSpec {
      false, false, State::Normal, std::nullopt,
      {
        control,
        {Qt::green, Qt::black},                    // Success
        {Qt::yellow, Qt::black},                   // Warning
        transmit, transmit,                      // Error, Transmit
        {QColor {"#cc0000"}, Qt::white},           // Inhibited
        {QColor {"#ff7a05"}, Qt::black},           // Waiting
        information,
        {QColor {"#ffccff"}, Qt::black},           // Free text
        {QColor {"#99ffff"}, Qt::black},           // Replay
        {QColor {"#ffff33"}, Qt::black},           // Filtered
        {Qt::black, Qt::yellow},                   // Readout
        {QColor {"#dc0000"}, Qt::yellow},          // Out of band
        {control.background, QColor {"#b00000"}}, // Armed
        {QColor {"#ff4141"}, progress_text},      // TX progress
        {QColor {"#96c9f6"}, progress_text},      // RX progress
        {QColor {"#ff9999"}, Qt::black},           // Finishing
        {Qt::white, QColor {"#b40000"}},           // Invalid input
        {QColor {"#ffa500"}, Qt::black},           // Rig recovery
        {Qt::red, Qt::black},                      // Rig fault
        {QColor {"#0050c0"}, Qt::white},           // Macro selection
        {QColor {"#99dd99"}, Qt::black},           // Receiving pill
        pill_transmit,
        {QColor {"#ffb266"}, Qt::black},           // Waiting pill
        {QColor {"#aaaaaa"}, Qt::black},           // Decode heading
        QColor {"#ececec"},                       // Progress track
      },
      {{
        information,                             // Echo
        {QColor {"#ff9933"}, Qt::black},           // FreqCal
        {QColor {"#99ff66"}, Qt::black},           // FST4
        {QColor {"#6699ff"}, Qt::black},           // FST4W
        {QColor {"#ff0099"}, Qt::black},           // FT4
        {QColor {"#ff6699"}, Qt::black},           // FT8
        {QColor {"#cc99ff"}, Qt::black},           // JT4
        {QColor {"#ff6ec7"}, Qt::black},           // JT9
        {QColor {"#66ff66"}, Qt::black},           // JT65
        {QColor {"#9999ff"}, Qt::black},           // JTTY
        pill_transmit,                            // MSK144
        {QColor {"#99ff33"}, Qt::black},           // Q65
        {QColor {"#ff66ff"}, Qt::black},           // WSPR
      }},
      {{
        {QColor {"#b7b7b7"}, QColor {"#1a1a1a"}}, // Separator
        {QColor {"#626262"}, Qt::white},           // Queued
        {Qt::yellow, Qt::black},                   // Transmitted
        {QColor {"#ff69b4"}, Qt::black},           // QSY
        {Qt::white, Qt::black},                    // Hound
        {QColor {"#bf4200"}, Qt::white},           // Match
        {QColor {"#0055d6"}, Qt::white},           // Grid match
        {QColor {"#aa007f"}, Qt::white},           // Whitelist
        {QColor {"#c3c3c3"}, Qt::black},           // Worked
        {QColor {"#646464"}, Qt::yellow},          // Ignored
        {QColor {"#550000"}, Qt::yellow},          // Blocked
        {QColor {"#732bf5"}, Qt::white},           // Territory
        {QColor {"#b92c39"}, Qt::white},           // DX call
        {QColor {"#0000c8"}, Qt::white},           // DX grid
      }},
    };
  } ();

  ThemeSpec const dark_theme = [] {
    QColor const window {"#202020"};
    QColor const base {"#181818"};
    QColor const control {"#2a2a2a"};
    QColor const text {"#e8e8e8"};
    QColor const midlight {"#383838"};
    StateColors const success {QColor {"#244837"}, QColor {"#c3f1d1"}};
    StateColors const error {QColor {"#612c39"}, QColor {"#ffe3e7"}};
    StateColors const transmit {QColor {"#78343d"}, QColor {"#ffe5e8"}};
    StateColors const pending {QColor {"#57371f"}, QColor {"#ffdfb5"}};
    StateColors const information {QColor {"#233e47"}, QColor {"#caf2fa"}};
    StateColors const green {QColor {"#284137"}, QColor {"#caeedc"}};
    StateColors const blue {QColor {"#2f3b56"}, QColor {"#dee8ff"}};
    StateColors const violet {QColor {"#413652"}, QColor {"#eedfff"}};
    StateColors const rose {QColor {"#4b3344"}, QColor {"#f6dced"}};
    StateColors const amber {QColor {"#443925"}, QColor {"#f8e9c8"}};
    return ThemeSpec {
      true, true, State::Idle,
      PaletteTokens {
        window, base, control, midlight, QColor {"#454545"}, QColor {"#787878"}, QColor {"#101010"},
        text, QColor {"#a6a6a6"}, Qt::white,
        QColor {"#69aaf5"}, base, QColor {"#91a8bf"}, QColor {"#414141"}, text, QColor {"#c5a6ee"},
      },
      {
        {control, text},
        success,
        {QColor {"#604916"}, QColor {"#fff1bb"}},  // Warning
        error, transmit,
        {QColor {"#4a242e"}, QColor {"#ffdbe1"}},  // Inhibited
        pending, information,
        {QColor {"#47364b"}, QColor {"#f7e0fa"}},  // Free text
        {QColor {"#253944"}, QColor {"#d1edf8"}},  // Replay
        {QColor {"#453e21"}, QColor {"#f2e9b0"}},  // Filtered
        {QColor {"#1b1b1b"}, QColor {"#f2d58d"}}, // Readout
        {QColor {"#682e39"}, QColor {"#fff1b5"}},  // Out of band
        {QColor {"#392a32"}, QColor {"#ffc0c7"}},  // Armed
        {QColor {"#813341"}, text},                // TX progress
        {QColor {"#1c5277"}, text},                // RX progress
        {QColor {"#513042"}, QColor {"#f7d5df"}},  // Finishing
        {base, QColor {"#ffc0c7"}},                // Invalid input
        pending, error,                           // Rig recovery, Rig fault
        {QColor {"#294d74"}, QColor {"#e5f2ff"}},  // Macro selection
        success, transmit, pending,               // Receiving, transmitting, waiting pills
        {midlight, text},                         // Decode heading
        window,                                  // Progress track
      },
      {{information, amber, green, blue, rose, rose, violet, rose, green, blue, rose, green, violet}},
      {{
        {QColor {"#373737"}, text},                // Separator
        {QColor {"#3d3d3d"}, QColor {"#d6d6d6"}},  // Queued
        {QColor {"#554321"}, QColor {"#fae7b3"}},  // Transmitted
        {QColor {"#4a2f42"}, QColor {"#f7d9ec"}},  // QSY
        {QColor {"#303941"}, QColor {"#e7eff4"}},  // Hound
        {QColor {"#583522"}, QColor {"#ffdfc9"}},  // Match
        {QColor {"#244565"}, QColor {"#d7ecff"}},  // Grid match
        {QColor {"#4b2d49"}, QColor {"#f7daf5"}},  // Whitelist
        {QColor {"#3d3d3d"}, text},                // Worked
        {QColor {"#444020"}, QColor {"#f5e9a9"}},  // Ignored
        {QColor {"#4c2229"}, QColor {"#ffe7a3"}},  // Blocked
        {QColor {"#3d3156"}, QColor {"#f1e3ff"}},  // Territory
        {QColor {"#5b3038"}, QColor {"#ffe4e8"}},  // DX call
        {QColor {"#313c5d"}, QColor {"#e3ebff"}},  // DX grid
      }},
    };
  } ();

  ThemeSpec const colorblind_safe_theme = [] {
    StateColors const Idle {QColor {"#2a2a2a"}, QColor {"#eff4f8"}};
    StateColors const Active {QColor {"#2176ae"}, QColor {"#ffffff"}};
    StateColors const Warning {QColor {"#f6cb56"}, QColor {"#171617"}};
    StateColors const Error {QColor {"#f1836b"}, QColor {"#171617"}};
    StateColors const Transmit {QColor {"#ae416c"}, QColor {"#ffffff"}};
    StateColors const Inhibited {QColor {"#54274b"}, QColor {"#ffd9ec"}};
    StateColors const Waiting {QColor {"#8b5d12"}, QColor {"#fff6dc"}};
    StateColors const Information {QColor {"#204553"}, QColor {"#c9f6ff"}};
    StateColors const FreeText {QColor {"#46395b"}, QColor {"#ede2ff"}};
    StateColors const Replay {QColor {"#284875"}, QColor {"#ddebff"}};
    StateColors const Filtered {QColor {"#433919"}, QColor {"#f8e9ae"}};
    StateColors const Readout {QColor {"#1b1b1b"}, QColor {"#a8e4ff"}};
    StateColors const OutOfBand {QColor {"#6a3026"}, QColor {"#ffe1c7"}};
    StateColors const Armed {QColor {"#2a2a2a"}, QColor {"#f6cb56"}};
    StateColors const TransmitProgress {QColor {"#8a3657"}, QColor {"#fff4f7"}};
    StateColors const ReceiveProgress {QColor {"#154f75"}, QColor {"#fff4f7"}};
    StateColors const Finishing {QColor {"#6d405e"}, QColor {"#ffe0f2"}};
    StateColors const InvalidInput {QColor {"#181818"}, QColor {"#ffaa95"}};
    StateColors const Selection {QColor {"#234c76"}, QColor {"#e7f3ff"}};
    StateColors const Heading {QColor {"#383838"}, QColor {"#eff4f8"}};
    StateColors const Separator {QColor {"#343a43"}, QColor {"#e8eff7"}};
    StateColors const Queued {QColor {"#353f50"}, QColor {"#dce9fc"}};
    StateColors const Transmitted {QColor {"#492a39"}, QColor {"#ffdced"}};
    StateColors const Whitelist {QColor {"#40315f"}, QColor {"#f0e5ff"}};
    StateColors const DxCall {QColor {"#5b283a"}, QColor {"#ffe2ee"}};
    return ThemeSpec {
      true, true, State::Idle,
      PaletteTokens {
        QColor {"#202020"}, QColor {"#181818"}, QColor {"#2a2a2a"}, QColor {"#383838"}, QColor {"#454545"}, QColor {"#787878"}, QColor {"#101010"},
        QColor {"#eff4f8"}, QColor {"#b5bdc7"}, QColor {"#ffffff"},
        QColor {"#69aaf5"}, QColor {"#181818"}, QColor {"#91a8bf"}, QColor {"#414141"}, QColor {"#eff4f8"}, QColor {"#c5a6ee"},
      },
      {
        Idle, Active, Warning, Error, Transmit, Inhibited, Waiting, Information,
        FreeText, Replay, Filtered, Readout, OutOfBand, Armed, TransmitProgress,
        ReceiveProgress, Finishing, InvalidInput, Waiting, Error, Selection,
        Active, Transmit, Waiting, Heading, QColor {"#202020"},
      },
      {{Information, Filtered, Information, Replay, Inhibited, Inhibited,
        FreeText, Inhibited, Information, Replay, Inhibited, Information, FreeText}},
      {{Separator, Queued, Transmitted, FreeText, Information, Waiting, Replay,
        Whitelist, Separator, Filtered, Inhibited, FreeText, DxCall, Replay}},
    };
  } ();

  ThemeSpec const night_red_theme = [] {
    StateColors const Idle {QColor {"#180000"}, QColor {"#f90000"}};
    StateColors const Active {QColor {"#f00000"}, QColor {"#000000"}};
    StateColors const Warning {QColor {"#120000"}, QColor {"#ff0000"}};
    StateColors const Error {QColor {"#f80000"}, QColor {"#000000"}};
    StateColors const Transmit {QColor {"#ff0000"}, QColor {"#000000"}};
    StateColors const Inhibited {QColor {"#150000"}, QColor {"#f50000"}};
    StateColors const Waiting {QColor {"#200000"}, QColor {"#f90000"}};
    StateColors const Information {QColor {"#0c0000"}, QColor {"#f70000"}};
    StateColors const FreeText {QColor {"#1a0000"}, QColor {"#ff0000"}};
    StateColors const Replay {QColor {"#0a0000"}, QColor {"#f50000"}};
    StateColors const Filtered {QColor {"#1c0000"}, QColor {"#f60000"}};
    StateColors const Readout {QColor {"#000000"}, QColor {"#ff0000"}};
    StateColors const OutOfBand {QColor {"#f40000"}, QColor {"#000000"}};
    StateColors const Armed {QColor {"#180000"}, QColor {"#ff0000"}};
    StateColors const TransmitProgress {QColor {"#ff0000"}, QColor {"#000000"}};
    StateColors const ReceiveProgress {QColor {"#f00000"}, QColor {"#000000"}};
    StateColors const Finishing {QColor {"#220000"}, QColor {"#ff0000"}};
    StateColors const InvalidInput {QColor {"#000000"}, QColor {"#ff0000"}};
    StateColors const Selection {QColor {"#f70000"}, QColor {"#000000"}};
    StateColors const Heading {QColor {"#1a0000"}, QColor {"#f90000"}};
    StateColors const Separator {QColor {"#100000"}, QColor {"#f40000"}};
    StateColors const Queued {QColor {"#180000"}, QColor {"#f50000"}};
    StateColors const Transmitted {QColor {"#200000"}, QColor {"#ff0000"}};
    StateColors const Whitelist {QColor {"#1e0000"}, QColor {"#fc0000"}};
    StateColors const DxCall {QColor {"#220000"}, QColor {"#ff0000"}};
    return ThemeSpec {
      true, true, State::Idle,
      PaletteTokens {
        QColor {"#100000"}, QColor {"#000000"}, QColor {"#180000"}, QColor {"#1a0000"}, QColor {"#4a0000"}, QColor {"#bc0000"}, QColor {"#080000"},
        QColor {"#f90000"}, QColor {"#f40000"}, QColor {"#ff0000"},
        QColor {"#f70000"}, QColor {"#000000"}, QColor {"#f00000"}, QColor {"#1c0000"}, QColor {"#f90000"}, QColor {"#f20000"},
      },
      {
        Idle, Active, Warning, Error, Transmit, Inhibited, Waiting, Information,
        FreeText, Replay, Filtered, Readout, OutOfBand, Armed, TransmitProgress,
        ReceiveProgress, Finishing, InvalidInput, Waiting, Error, Selection,
        Active, Transmit, Waiting, Heading, QColor {"#000000"}, QColor {"#ff0000"},
      },
      {{Information, Filtered, Information, Replay, Inhibited, Inhibited,
        FreeText, Inhibited, Information, Replay, Inhibited, Information, FreeText}},
      {{Separator, Queued, Transmitted, FreeText, Information, Waiting, Replay,
        Whitelist, Separator, Filtered, Inhibited, FreeText, DxCall, Replay}},
      {QColor {"#1c0000"}, QColor {"#fc0000"}},
    };
  } ();

  std::array const theme_specs {&light_theme, &dark_theme, &colorblind_safe_theme, &night_red_theme};
  static_assert (theme_specs.size () == index (Id::Count));

  Id active_id {Id::Light};
  bool active_system_contrast {};

  ThemeSpec const& spec_for (Id id) {return *theme_specs[index (id)];}

  enum class Paint {Pair, Foreground, Progress};
  using ColorRole = StateColors WidgetColors::*;

  struct StateStyle
  {
    char const * name;
    ColorRole role;
    Paint paint {Paint::Pair};
  };

  StateStyle constexpr state_styles[] {
    {"idle", &WidgetColors::control},
    {"active", &WidgetColors::success},
    {"warning", &WidgetColors::warning},
    {"error", &WidgetColors::error},
    {"transmit", &WidgetColors::transmit},
    {"inhibited", &WidgetColors::inhibited},
    {"waiting", &WidgetColors::pending},
    {"information", &WidgetColors::information},
    {"freeText", &WidgetColors::free_text},
    {"replay", &WidgetColors::replay},
    {"filtered", &WidgetColors::filtered},
    {"readout", &WidgetColors::readout},
    {"outOfBand", &WidgetColors::out_of_band},
    {"armed", &WidgetColors::armed},
    {"transmitProgress", &WidgetColors::tx_progress, Paint::Progress},
    {"receiveProgress", &WidgetColors::rx_progress, Paint::Progress},
    {"finishing", &WidgetColors::finishing},
    {"invalidInput", &WidgetColors::invalid_input, Paint::Foreground},
  };
  static_assert (std::size (state_styles) == index (State::Count) - index (State::Idle));

  struct WidgetStateStyle
  {
    char const * widget_class;
    char const * object_name;
    State state;
    ColorRole role;
    char const * alias {};
    bool only_enabled {};
  };

  // Keep the existing property values available to command-line stylesheets.
  WidgetStateStyle constexpr widget_state_styles[] {
    {"QLabel", "labelJttyPttState", State::Active, &WidgetColors::pill_receive, "jttyReceive"},
    {"QLabel", "labelJttyPttState", State::Transmit, &WidgetColors::pill_transmit, "jttyTransmit"},
    {"QLabel", "labelJttyPttState", State::Waiting, &WidgetColors::pill_waiting, "jttyDiddle"},
    {"QLabel", "labelJttyPttState", State::Finishing, &WidgetColors::finishing, "jttyFinishing"},
    {"QSpinBox", "sbTxPercent", State::Warning, &WidgetColors::warning, "noTxPercentage", true},
    {"QPushButton", "readFreq", State::Warning, &WidgetColors::rig_recovery},
    {"QPushButton", "readFreq", State::Error, &WidgetColors::rig_fault},
  };

  constexpr std::array document_names {
    "Separator", "Queued", "Transmitted", "QSY", "Hound", "Match", "Grid match",
    "Whitelist", "Worked", "Ignored", "Blocked", "Territory", "DX call", "DX grid",
  };
  static_assert (document_names.size () == index (Text::Count));

  double luminance (QColor const& color)
  {
    auto const linear = [] (double channel) {
      return channel <= 0.04045 ? channel / 12.92 : std::pow ((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear (color.redF ()) + 0.7152 * linear (color.greenF ()) + 0.0722 * linear (color.blueF ());
  }

  StateStyle const& style_for (State state)
  {
    return state_styles[index (state) - index (State::Idle)];
  }

  QString state_selector (char const * name)
  {
    return QStringLiteral ("[wsjtxState=\"%1\"]").arg (QLatin1String {name});
  }

  char const * state_name (WidgetStateStyle const& style)
  {
    return style.alias ? style.alias : style_for (style.state).name;
  }

  struct ColorRule
  {
    QString selector;
    StateColors colors;
    Paint paint {Paint::Pair};
  };

  template<typename Visit>
  void visit_rules (ThemeSpec const& spec, bool external, Visit visit)
  {
    for (auto const& style : state_styles)
      {
        auto selector = state_selector (style.name);
        switch (style.paint)
          {
          case Paint::Pair:
            // Match the specificity of QPushButton:checked in external themes.
            selector = external ? '*' + selector + ", QPushButton" + selector : '*' + selector;
            break;
          case Paint::Foreground: selector = "QLineEdit" + selector + ":enabled, QLabel" + selector + ":enabled"; break;
          case Paint::Progress: selector.prepend ("QProgressBar"); break;
          }
        visit (ColorRule {selector, spec.widgets.*style.role, style.paint});
      }
    for (auto i = 0u; i < badge_names.size (); ++i)
      visit (ColorRule {'*' + state_selector (badge_names[i]), spec.badges[i]});
    for (auto const& style : widget_state_styles)
      {
        auto selector = QString::fromLatin1 (style.widget_class);
        // Aliases are unique to their widget. An ID would outrank a user rule for the same state.
        if (!external || !style.alias) selector += '#' + QLatin1String {style.object_name};
        selector += state_selector (state_name (style));
        if (style.only_enabled) selector += ":enabled";
        visit (ColorRule {selector, spec.widgets.*style.role});
      }

    auto const& widgets = spec.widgets;
    visit (ColorRule {"QPushButton[macroSet]:checked", widgets.selection});
    visit (ColorRule {"QLabel#lh_decodes_headings_label, QLabel#rh_decodes_headings_label", widgets.decode_heading});
    visit (ColorRule {"QLabel#labUTC", widgets.readout});
    visit (ColorRule {"QPushButton#DecodeButton:checked", widgets.information});
    visit (ColorRule {"QPushButton#pbAlerts:checked", widgets.success});
    visit (ColorRule {"QPushButton#tuneButton:checked, QPushButton#pbTxNext:checked, QPushButton#test_PTT_push_button:checked", widgets.transmit});
    visit (ColorRule {"QCheckBox#cbUploadWSPR_Spots:unchecked", widgets.warning});
    visit (ColorRule {"QLabel#sunNoiseWarning", widgets.warning});
    visit (ColorRule {"QLineEdit[wsjtxShorthand=\"true\"]", widgets.information});
    visit (ColorRule {"QComboBox#tx5[wsjtxShorthand=\"true\"]", widgets.information});
    for (auto state : {State::FreeText, State::Information, State::Warning})
      {
        auto const& style = style_for (state);
        auto const selector = state_selector (style.name);
        visit (ColorRule {"QLineEdit" + selector + ", QComboBox#tx5" + selector, widgets.*style.role});
      }
  }

  QString color_rule (QString const& selector, StateColors const& colors)
  {
    return QStringLiteral ("\n%1 {background-color: %2; color: %3;}").arg (
      selector, colors.background.name (), colors.foreground.name ());
  }

  StateColors progress_track_colors (ThemeSpec const& spec, ColorRule const& rule)
  {
    return {spec.widgets.progress_track, spec.widgets.progress_track_text.value_or (rule.colors.foreground)};
  }

  QString style_rule (ThemeSpec const& spec, ColorRule const& rule)
  {
    switch (rule.paint)
      {
      case Paint::Foreground:
        return '\n' + rule.selector + " {color: " + rule.colors.foreground.name () + ";}";
      case Paint::Progress:
        return color_rule (rule.selector, progress_track_colors (spec, rule))
          + QStringLiteral ("\n%1 {text-align: center; border: 1px solid palette(mid); border-radius: 3px;}"
                            "\n%1::chunk {background-color: %2;}").arg (rule.selector, rule.colors.background.name ());
      case Paint::Pair:
        return color_rule (rule.selector, rule.colors);
      }
    Q_UNREACHABLE ();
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
    palette.setColor (QPalette::Disabled, QPalette::Mid, tokens.light);
    palette.setColor (QPalette::Dark, tokens.base);
    palette.setColor (QPalette::Shadow, tokens.shadow);
    palette.setColor (QPalette::BrightText, tokens.bright_text);
    palette.setColor (QPalette::Highlight, tokens.highlight);
    palette.setColor (QPalette::HighlightedText, tokens.highlight_text);
    palette.setColor (QPalette::Inactive, QPalette::Highlight, tokens.inactive_highlight);
    palette.setColor (QPalette::Disabled, QPalette::Highlight, tokens.disabled_highlight);
    palette.setColor (QPalette::Disabled, QPalette::HighlightedText, tokens.disabled_highlight_text);
    palette.setColor (QPalette::Link, tokens.highlight);
#if QT_VERSION >= QT_VERSION_CHECK (6, 6, 0)
    palette.setColor (QPalette::Accent, tokens.highlight);
#endif
    palette.setColor (QPalette::LinkVisited, tokens.link_visited);
#if QT_VERSION >= QT_VERSION_CHECK (5, 12, 0)
    palette.setColor (QPalette::PlaceholderText, tokens.muted_text);
#endif
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
      palette.setColor (QPalette::Disabled, role, tokens.muted_text);
    return palette;
  }

  QColor control_border_color (QStyleOption const * option)
  {
    auto const enabled = option->state.testFlag (QStyle::State_Enabled);
    auto const group = enabled
      ? (option->state.testFlag (QStyle::State_Active) ? QPalette::Active : QPalette::Inactive)
      : QPalette::Disabled;
    if (enabled && option->state.testFlag (QStyle::State_HasFocus))
      return option->palette.color (group, QPalette::Highlight);
    return option->palette.color (group, QPalette::Mid);
  }

  class DarkFusionStyle final : public QProxyStyle
  {
  public:
    DarkFusionStyle ()
      : QProxyStyle {QStyleFactory::create (QStringLiteral ("Fusion"))}
    {
    }

    void drawPrimitive (PrimitiveElement element, QStyleOption const * option,
                        QPainter * painter, QWidget const * widget) const override
    {
      QProxyStyle::drawPrimitive (element, option, painter, widget);
      if (!option || !painter || option->rect.width () <= 2 || option->rect.height () <= 2) return;
      switch (element)
        {
        case PE_IndicatorCheckBox:
        case PE_IndicatorItemViewItemCheck:
          painter->save ();
          painter->setRenderHint (QPainter::Antialiasing, false);
          painter->setPen (QPen {control_border_color (option), 1});
          painter->setBrush (Qt::NoBrush);
          painter->drawRect (QRectF {option->rect}.adjusted (0.5, 0.5, -0.5, -0.5));
          painter->restore ();
          break;
        case PE_IndicatorRadioButton:
          {
            painter->save ();
            painter->setRenderHint (QPainter::Antialiasing, true);
            painter->setPen (QPen {control_border_color (option), Theme::nightRendering () ? 2.0 : 1.0});
            painter->setBrush (Qt::NoBrush);
            QPointF const center {option->rect.center () + QPoint {1, 1}};
            qreal const radius = (option->rect.width () + (option->rect.width () + 1) % 2) / 2.0 - 1.0;
            painter->drawEllipse (center, radius, radius);
            painter->restore ();
            break;
          }
        case PE_FrameLineEdit:
          if (!option->state.testFlag (State_HasFocus))
            {
              painter->save ();
              painter->setRenderHint (QPainter::Antialiasing, true);
              painter->setPen (QPen {control_border_color (option), 1});
              painter->setBrush (Qt::NoBrush);
              painter->drawRoundedRect (QRectF {option->rect}.adjusted (0.5, 0.5, -0.5, -0.5), 2.0, 2.0);
              painter->restore ();
            }
          break;
        default:
          break;
        }
    }

    void drawComplexControl (ComplexControl control, QStyleOptionComplex const * option,
                             QPainter * painter, QWidget const * widget) const override
    {
      QProxyStyle::drawComplexControl (control, option, painter, widget);
      if (control == CC_SpinBox && option && painter
          && !option->state.testFlag (State_HasFocus)
          && option->rect.width () > 2 && option->rect.height () > 2)
        {
          painter->save ();
          painter->setRenderHint (QPainter::Antialiasing, true);
          painter->setPen (QPen {control_border_color (option), 1});
          painter->setBrush (Qt::NoBrush);
          painter->drawRoundedRect (QRectF {option->rect}.adjusted (0.5, 0.5, -0.5, -0.5), 2.0, 2.0);
          painter->restore ();
        }
    }
  };

  QString read_style_sheet (QString const& path)
  {
    QFile file {path};
    if (!file.open (QIODevice::ReadOnly))
      {
        qWarning () << "Could not load stylesheet" << path << file.errorString ();
        return {};
      }
    auto const source = QTextStream {&file}.readAll ();
    // Qt resolves relative images only when the entire application sheet is a file URL.
    auto const directory = QFileInfo {file}.absoluteDir ();
    QRegularExpression const url {QStringLiteral (R"qss(\burl\(\s*(?:"([^"]+)"|'([^']+)'|([^)'"]+))\s*\))qss")};
    auto urls = url.globalMatch (source);
    QString result;
    qsizetype offset = 0;
    while (urls.hasNext ())
      {
        auto const match = urls.next ();
        auto const asset = match.captured (match.lastCapturedIndex ()).trimmed ();
        if (!QDir::isRelativePath (asset)) continue;
        result += source.mid (offset, match.capturedStart () - offset);
        result += "url(\"" + directory.absoluteFilePath (asset) + "\")";
        offset = match.capturedEnd ();
      }
    return result + source.mid (offset);
  }

  QString style_sheet (ThemeSpec const& spec, QFont const& font, bool system_contrast, bool external)
  {
    auto sheet = main_window_style_sheet (spec.uses_fusion_style && !system_contrast, font);
    if (system_contrast)
      return sheet + "\nQLabel#labelJttyPttState[wsjtxState] {font-weight: bold; font-size: 14pt; padding: 2px 8px;}";
    sheet += "\nQPushButton[wsjtxState], QPushButton#monitorButton, QPushButton#DX_Call_Button, "
             "QPushButton#DecodeButton:checked, QPushButton#pbAlerts:checked, "
             "QPushButton#tuneButton:checked, QPushButton#pbTxNext:checked, QPushButton#test_PTT_push_button:checked {"
             "border: 1px solid palette(mid); border-radius: 4px; padding: 3px;}"
             "\nQPushButton[wsjtxState]:focus, QPushButton#monitorButton:focus, "
             "QPushButton#DX_Call_Button:focus {border-color: palette(highlight);}"
             "\nQPushButton[wsjtxState]:pressed {border-color: palette(dark);}"
             "\nQPushButton#readFreq {font-family: Helvetica; font-size: 9pt; font-weight: bold;"
             "border: 1px solid palette(mid); border-radius: 10px; min-width: 20px; min-height: 20px;"
             "max-width: 20px; max-height: 20px; padding: 0;}"
             "\nQFrame#messageSelectorFocusFrame {border: 2px solid palette(highlight); border-radius: 4px;}"
             "\nQLabel#labAz {border: 0;}"
             "\nQLabel#save_path_display_label, QLabel#azel_path_display_label {"
             "background-color: palette(base); color: palette(text);}"
             "\nQRadioButton#txrb1, QRadioButton#txrb2, QRadioButton#txrb3, "
             "QRadioButton#txrb4, QRadioButton#txrb5, QRadioButton#txrb6 {margin-left: 10%; margin-right: 0%;}";
#ifdef Q_OS_MACOS
    sheet += "\nQPushButton#DX_Call_Button {margin-left: 6px; margin-right: 6px;}";
#endif
    sheet += "\nQPushButton[macroSet] {padding: 2px 10px;}"
             "\nQPushButton[macroSet]:checked {font-weight: bold; border: 1px solid palette(mid); border-radius: 3px;}"
             "\nQLabel#labelJttyPttState[wsjtxState] {font-weight: bold; font-size: 14pt;"
             "border-radius: 4px; padding: 2px 8px;}";
    visit_rules (spec, external, [&] (ColorRule const& rule) {sheet += style_rule (spec, rule);});
    sheet += QStringLiteral ("\nQFrame#hideConfirmationStrip[wsjtxState=\"information\"] QLabel, "
                             "QFrame#hideConfirmationStrip[wsjtxState=\"information\"] QToolButton "
                             "{background-color: transparent; color: %1;}")
               .arg (spec.widgets.information.foreground.name ());
    sheet += "\nQLabel" + state_selector (style_for (State::Inhibited).name) + " {font-weight: bold;}";
    return sheet;
  }

  QString active_base_style;
}

Theme::Id Theme::activeId () {return active_id;}

bool Theme::darkChrome () {return spec_for (activeId ()).dark_chrome;}

bool Theme::usesFusionStyling () {return !systemContrast () && spec_for (activeId ()).uses_fusion_style;}

QString Theme::baseStyleName () {return active_base_style;}

bool Theme::systemContrast () {return active_system_contrast;}

bool Theme::nightRendering () {return activeId () == Id::NightRed;}

QFileDialog::Options Theme::fileDialogOptions (QFileDialog::Options options)
{
  if (nightRendering ()) options |= QFileDialog::DontUseNativeDialog;
  return options;
}

StateColors Theme::systemColors (QPalette::ColorRole background, QPalette::ColorRole foreground)
{
#ifdef Q_OS_WIN
  if (systemContrast () && QGuiApplication::platformName () == QStringLiteral ("windows"))
    {
      auto const color = [] (int role) {
        auto const value = GetSysColor (role);
        return QColor {GetRValue (value), GetGValue (value), GetBValue (value)};
      };
      if (background == QPalette::Button) return {color (COLOR_BTNFACE), color (COLOR_BTNTEXT)};
      if (background == QPalette::Highlight) return {color (COLOR_HIGHLIGHT), color (COLOR_HIGHLIGHTTEXT)};
      return {color (COLOR_WINDOW), color (COLOR_WINDOWTEXT)};
    }
#endif
  auto const palette = QApplication::palette ();
  return {palette.color (background), palette.color (foreground)};
}

Theme::State Theme::idleAutoButtonState () {return spec_for (activeId ()).idle_auto_button;}

StateColors Theme::progressTrackColors (State state)
{
  auto const& widgets = spec_for (activeId ()).widgets;
  return {widgets.progress_track, widgets.progress_track_text.value_or (colors (state).foreground)};
}

StateColors Theme::colors (State state)
{
  return colors (state, activeId ());
}

StateColors Theme::colors (State state, Id id)
{
  if (state == State::Normal) return {};
  return spec_for (id).widgets.*style_for (state).role;
}

StateColors Theme::textColors (Text text)
{
  return textColors (text, activeId ());
}

StateColors Theme::textColors (Text text, Id id)
{
  return spec_for (id).document[index (text)];
}

QVector<Theme::ContrastPair> Theme::contrastPairs (Id id)
{
  auto const& spec = spec_for (id);
  QVector<ContrastPair> pairs;
  visit_rules (spec, false, [&] (ColorRule const& rule) {
    if (rule.paint == Paint::Progress)
      {
        pairs.push_back ({rule.selector + "::chunk", rule.colors});
        pairs.push_back ({rule.selector + " track", progress_track_colors (spec, rule)});
      }
    else
      pairs.push_back ({rule.selector, rule.colors});
  });
  for (auto i = 0u; i < document_names.size (); ++i)
    pairs.push_back ({QString::fromLatin1 (document_names[i]), spec.document[i]});
  if (spec.manual_highlight.background.isValid ())
    pairs.push_back ({QStringLiteral ("Manual highlight"), spec.manual_highlight});
  if (spec.palette)
    {
      auto const palette = make_palette (*spec.palette);
      using Role = QPalette::ColorRole;
      struct PalettePair {Role background; Role foreground; char const * name;};
      PalettePair constexpr palette_pairs[] {
        {QPalette::Window, QPalette::WindowText, "Window"},
        {QPalette::Base, QPalette::Text, "Base"},
        {QPalette::AlternateBase, QPalette::Text, "Alternate base"},
        {QPalette::Button, QPalette::ButtonText, "Button"},
        {QPalette::ToolTipBase, QPalette::ToolTipText, "Tooltip"},
        {QPalette::Highlight, QPalette::HighlightedText, "Highlight"},
        {QPalette::Base, QPalette::Link, "Link"},
        {QPalette::Base, QPalette::LinkVisited, "Visited link"},
      };
      for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
        for (auto const& pair : palette_pairs)
          pairs.push_back ({QStringLiteral ("Palette %1, group %2").arg (QLatin1String {pair.name}).arg (group),
                            {palette.color (group, pair.background), palette.color (group, pair.foreground)}});
    }
  return pairs;
}

StateColors Theme::renderText (TextStyle const& style)
{
  if (systemContrast ()) return {};
  if (nightRendering ())
    {
      if (style.authored.background.isValid ())
        {
          if (style.role) return textColors (*style.role);
          if (style.night_role) return textColors (*style.night_role);
          return spec_for (activeId ()).manual_highlight;
        }
      if (style.authored.foreground.isValid ())
        {
          StateColors const foreground_only {{}, textColors (Text::Transmitted).foreground};
          return style.role ? textColors (*style.role, foreground_only) : foreground_only;
        }
      return style.role ? textColors (*style.role) : StateColors {};
    }
  auto const colors = activeId () == Id::ColorblindSafe && style.colorblind ? *style.colorblind : style.authored;
  return style.role ? textColors (*style.role, colors) : colors;
}

QVariant Theme::saveTextStyle (TextStyle const& style)
{
  auto const value = [] (std::optional<Text> text) {return text ? static_cast<int> (*text) : -1;};
  return QVariantList {style.authored.background, style.authored.foreground, value (style.role),
                       style.colorblind ? style.colorblind->background : QColor {},
                       style.colorblind ? style.colorblind->foreground : QColor {},
                       value (style.night_role)};
}

Theme::TextStyle Theme::readTextStyle (QVariant const& saved)
{
  auto const row = saved.toList ();
  if (row.size () != 6) return {};
  auto const text = [] (int value) -> std::optional<Text> {
    if (value < 0 || value >= static_cast<int> (Text::Count)) return {};
    return static_cast<Text> (value);
  };
  StateColors const alternate {row[3].value<QColor> (), row[4].value<QColor> ()};
  return {{row[0].value<QColor> (), row[1].value<QColor> ()}, text (row[2].toInt ()),
          alternate.background.isValid () || alternate.foreground.isValid ()
            ? std::optional<StateColors> {alternate} : std::nullopt,
          text (row[5].toInt ())};
}

StateColors Theme::textColors (Text text, StateColors const& overrides)
{
  if (overrides.background.isValid ())
    return {overrides.background, effectiveForeground (overrides.background, overrides.foreground)};
  auto colors = textColors (text);
  if (overrides.foreground.isValid ()) colors.foreground = overrides.foreground;
  return colors;
}

double Theme::contrastRatio (QColor const& first, QColor const& second)
{
  auto const a = luminance (first);
  auto const b = luminance (second);
  return (std::max (a, b) + 0.05) / (std::min (a, b) + 0.05);
}

QColor Theme::contrastingText (QColor const& background)
{
  return contrastRatio (background, Qt::black) >= contrastRatio (background, Qt::white) ? Qt::black : Qt::white;
}

QColor Theme::effectiveForeground (QColor const& background, QColor const& foreground)
{
  if (!foreground.isValid () && background.isValid () && background.alpha () == 255)
    return contrastingText (background);
  return foreground;
}

void Theme::setState (QWidget * widget, State state)
{
  QVariant value;
  if (state != State::Normal)
    {
      auto const* name = style_for (state).name;
      for (auto const& scoped : widget_state_styles)
        if (scoped.alias && scoped.state == state && widget->objectName () == QLatin1String {scoped.object_name})
          {
            name = scoped.alias;
            break;
          }
      value = QString::fromLatin1 (name);
    }
  update_dynamic_property (widget, "wsjtxState", value);
}

void Theme::setMode (QWidget * widget, QString const& mode)
{
  for (auto const* name : badge_names)
    if (!mode.compare (QLatin1String {name}, Qt::CaseInsensitive))
      {
        update_dynamic_property (widget, "wsjtxState", QString::fromLatin1 (name));
        return;
      }
  setState (widget, State::Normal);
}

Theme::Theme (QApplication& app)
  : app_ {app}
  , system_ {std::make_unique<SystemAppearance> (app)}
  , external_sheet_ {app.styleSheet ()}
{
  // QApplication's file stylesheet has a literal prefix, followed by a Qt file path.
  QString const prefix {QStringLiteral ("file:///")};
  if (external_sheet_.startsWith (prefix))
    {
      auto const path = external_sheet_.mid (prefix.size ());
      bundled_dark_sheet_ = path == ":/qdarkstyle/style.qss";
      external_sheet_ = read_style_sheet (path);
    }

  // Read the underlying style's name before the stylesheet wraps it.
  if (!app_.styleSheet ().isEmpty ()) app_.setStyleSheet ({});
  auto const startup_palette = app_.palette ();
  startup_dark_ = luminance (startup_palette.color (QPalette::WindowText))
    > luminance (startup_palette.color (QPalette::Window));
  native_style_ = app_.style ()->objectName ();
  connect (system_.get (), &SystemAppearance::changed, this, [this] {
    if (follow_system_) Q_EMIT systemAppearanceChanged ();
  });
#ifdef Q_OS_MACOS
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
#ifdef Q_OS_WIN
  if (app_.platformName () == QStringLiteral ("windows")) app_.installEventFilter (this);
#endif
}

ThemeProgressBar::ThemeProgressBar ([[maybe_unused]] Theme const& theme)
{
#if defined (Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  // Qt 5 needs a stylesheet because the native bar can be blank on Tahoe (QTBUG-138947).
  // Qt 6.12 includes https://github.com/qt/qtbase/commit/ae6f389942d60959fcae0f5d9f2bb6eadd8efb06.
  // Fusion draws the time label that Cocoa's progress style omits.
  if (!theme.hasExternalStyleSheet ())
    {
      period_style_ = QStyleFactory::create (QStringLiteral ("Fusion"));
      if (period_style_) period_style_->setParent (this);
    }
#endif
}

void ThemeProgressBar::setTransmitProgress (bool transmit)
{
  bool const changed = transmit_progress_ != transmit;
  transmit_progress_ = transmit;
  if (period_style_)
    {
      if (changed) update ();
      return;
    }

  auto receive = State::Normal;
#if defined (Q_OS_MACOS) || defined (Q_OS_WIN)
  receive = State::ReceiveProgress;
#endif
  Theme::setState (this, transmit ? State::TransmitProgress : receive);
}

void ThemeProgressBar::paintEvent (QPaintEvent * event)
{
  bool const night = Theme::nightRendering ();
  if (!night && (!period_style_ || Theme::systemContrast ()))
    {
      QProgressBar::paintEvent (event);
      return;
    }

  auto const state = transmit_progress_ ? State::TransmitProgress : State::ReceiveProgress;
  auto const track = Theme::progressTrackColors (state);
  auto const chunk = Theme::colors (state);
  if (!night)
    {
      QStyleOptionProgressBar option;
      initStyleOption (&option);
      option.palette.setColor (QPalette::Base, track.background);
      option.palette.setColor (QPalette::Text, track.foreground);
      option.palette.setColor (QPalette::Highlight, chunk.background);
      option.palette.setColor (QPalette::HighlightedText, chunk.foreground);
      QPainter painter {this};
      period_style_->drawControl (QStyle::CE_ProgressBar, &option, &painter, this);
      return;
    }

  auto const well = rect ().adjusted (1, 1, -1, -1);
  auto const span = static_cast<double> (maximum ()) - minimum ();
  auto const fraction = span > 0. ? std::clamp ((value () - static_cast<double> (minimum ())) / span, 0., 1.) : 0.;
  QRect fill;
  if (orientation () == Qt::Horizontal)
    {
      auto const extent = qRound (well.width () * fraction);
      auto const reverse = invertedAppearance () != (layoutDirection () == Qt::RightToLeft);
      fill = {reverse ? well.right () + 1 - extent : well.left (), well.top (), extent, well.height ()};
    }
  else
    {
      auto const extent = qRound (well.height () * fraction);
      fill = {well.left (), invertedAppearance () ? well.top () : well.bottom () + 1 - extent, well.width (), extent};
    }

  QPainter painter {this};
  painter.fillRect (rect (), palette ().color (QPalette::Mid));
  painter.fillRect (well, track.background);
  painter.fillRect (fill, chunk.background);
  if (isTextVisible ())
    {
      painter.setClipRegion (QRegion {well}.subtracted (QRegion {fill}));
      painter.setPen (track.foreground);
      painter.drawText (well, Qt::AlignCenter, text ());
      painter.setClipRect (fill);
      painter.setPen (chunk.foreground);
      painter.drawText (well, Qt::AlignCenter, text ());
    }
}

Theme::~Theme ()
{
#ifdef Q_OS_WIN
  app_.removeEventFilter (this);
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  if (!QCoreApplication::closingDown ()) setWindowsColorScheme (std::nullopt);
#endif
#endif
}

Theme::Id Theme::resolveSystemTheme ()
{
#ifdef Q_OS_MACOS
  if (app_.platformName () == QStringLiteral ("cocoa")) setMacApplicationAppearance (std::nullopt);
#endif
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  setWindowsColorScheme (std::nullopt);
#endif
  system_->start ();
  switch (system_->scheme ())
    {
    case SystemAppearance::Scheme::Light: return Id::Light;
    case SystemAppearance::Scheme::Dark: return Id::Dark;
    case SystemAppearance::Scheme::Unknown: return startup_dark_ ? Id::Dark : Id::Light;
    }
  Q_UNREACHABLE ();
}

bool Theme::suppressStartupArtwork (std::optional<Id> requested)
{
  if (requested) return *requested == Id::NightRed;
  resolveSystemTheme ();
  return system_->highContrast () || system_->pending ();
}

void Theme::apply (std::optional<Id> requested, QFont const& font)
{
  follow_system_ = !requested;
  auto const id = requested ? *requested : resolveSystemTheme ();
  auto const contrast = follow_system_ && system_->highContrast ();
  auto const entered_or_left_contrast = contrast != systemContrast ();
  auto const changed = id != activeId () || entered_or_left_contrast;
#ifdef Q_OS_WIN
  auto const had_night_caption = nightRendering ();
#endif
  active_id = id;
  active_system_contrast = contrast;
  auto const& spec = spec_for (id);
#ifdef Q_OS_MACOS
  if (requested && app_.platformName () == QStringLiteral ("cocoa"))
    setMacApplicationAppearance (spec.dark_chrome);
#endif
#if defined (Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
  if (requested)
    setWindowsColorScheme (spec.dark_chrome ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
#endif
  if (contrast)
    {
      active_base_style = native_style_;
      if (entered_or_left_contrast) app_.setStyle (native_style_);
      if (app_.testAttribute (Qt::AA_SetPalette)) app_.setPalette (QPalette {});
    }
  else
    {
      active_base_style = spec.uses_fusion_style ? QStringLiteral ("Fusion") : light_style_;
      if (changed || (!spec.palette && app_.palette () != light_palette_))
        {
          if (spec.uses_fusion_style) app_.setStyle (new DarkFusionStyle);
          else app_.setStyle (light_style_);
          app_.setPalette (spec.palette ? make_palette (*spec.palette) : light_palette_);
        }
    }
  if (app_.font () != font) app_.setFont (font);
  auto sheet = style_sheet (spec, font, contrast, hasExternalStyleSheet ());
  // The bundled theme supplies generic checked-button colors. Custom rules take precedence on ties.
  if (bundled_dark_sheet_) sheet.prepend (external_sheet_ + '\n');
  else if (!external_sheet_.isEmpty ()) sheet += '\n' + external_sheet_;
  if (app_.styleSheet () != sheet) app_.setStyleSheet (sheet);
#ifdef Q_OS_WIN
  if (changed && app_.platformName () == QStringLiteral ("windows"))
    for (auto * widget : app_.topLevelWidgets ()) applyNativeChrome (widget, had_night_caption || entered_or_left_contrast);
#endif
}

#ifdef Q_OS_WIN
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
void Theme::setWindowsColorScheme (std::optional<Qt::ColorScheme> scheme)
{
  if (app_.platformName () != QStringLiteral ("windows") || windows_color_scheme_ == scheme) return;
  windows_color_scheme_ = scheme;
  auto const restore = qScopeGuard ([this] {
    updating_windows_color_scheme_ = false;
    system_->setIgnoreQtColorSchemeChanges (false);
  });
  updating_windows_color_scheme_ = true;
  system_->setIgnoreQtColorSchemeChanges (true);
  if (scheme) app_.styleHints ()->setColorScheme (*scheme);
  else app_.styleHints ()->unsetColorScheme ();
}
#endif

bool Theme::eventFilter (QObject * watched, QEvent * event)
{
  auto const type = event->type ();
  if (type == QEvent::Show || type == QEvent::WinIdChange
      || type == QEvent::ApplicationPaletteChange || type == QEvent::ThemeChange)
    {
#if QT_VERSION >= QT_VERSION_CHECK (6, 8, 0)
      if (type == QEvent::ThemeChange && updating_windows_color_scheme_) return false;
#endif
      if (auto * widget = qobject_cast<QWidget *> (watched); widget && widget->isWindow ())
        applyNativeChrome (widget);
    }
  return false;
}

void Theme::applyNativeChrome (QWidget * widget, [[maybe_unused]] bool reset) const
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
  auto const dark = darkChrome () && !systemContrast ();
  BOOL const immersive = dark ? TRUE : FALSE;
  DwmSetWindowAttribute (hwnd, immersive_dark_mode, &immersive, sizeof immersive);

#if QT_VERSION >= QT_VERSION_CHECK (6, 4, 0)
  if (!reset && !nightRendering ()) return;
#endif
  auto const captionColor = [this, dark] (QPalette::ColorRole role) -> COLORREF {
#if QT_VERSION >= QT_VERSION_CHECK (6, 4, 0)
    if (!nightRendering ()) return system_color;
#endif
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
