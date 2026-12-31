// -*- Mode: C++ -*-
#ifndef DISPLAYTEXT_H
#define DISPLAYTEXT_H

#include <functional>
#include <optional>
#include <initializer_list>
#include <QTextEdit>
#include <QFont>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QTimer>
#include <QVector>
#include "DecodeClassification.hpp"
#include "SpecialOperatingActivity.hpp"
#include "models/DecodeHighlightingModel.hpp"

#include "DecodeRules.hpp"

class QAction;
class QFrame;
class QLabel;
class QResizeEvent;
class QToolButton;
class Configuration;
class LogBook;
class DecodedText;
struct StateColors;
namespace DecodeRules {struct BuiltinRuleSettings;}

class DisplayText
  : public QTextEdit
{
  Q_OBJECT
public:
  explicit DisplayText(QWidget *parent = nullptr);
  void set_configuration (Configuration const * configuration, bool high_volume = false);
  void setContentFont (QFont const&);
  QFont contentFont () const {return char_font_;}
  void insertLineSpacer(QString const&);
  struct FormatDecodeRowOptions
  {
    QString my_call;
    QString mode;
    bool display_dxcc_entity {false};
    bool principal_prefix {false};
    bool cq_only {false};
    bool have_fspread {false};
    float fspread {0.0f};
    bool display_points {false};
    int points {-99};
    QString distance;
    std::optional<SpecialOperatingActivity> special_activity {};
    DecodeHighlightingModel::HighlightItems const * highlight_items {nullptr};
    bool allow_unknown_worked {false};
  };

  struct FormattedDecodeRow
  {
    QString text;
    int payload_start {0};
    int payload_end {0};
    DecodeHighlightingModel::ResolvedHighlight colors {DecodeHighlightingModel::Highlight::CQ, {}, {}};
    bool visible_under_cq_only {true};
    bool cq_row {false};
    bool field_highlighting {false};
    bool addressed_to_us {false};
    bool sent_by_us {false};
    bool worked_points_zero {false};
  };

  static bool isCQRow (DecodedText const&, bool highlight73);
  static FormattedDecodeRow formatDecodedRow (Configuration const * config,
                                              DecodedText const& decodedText,
                                              DecodeClassification const& classification,
                                              LogBook const& logBook,
                                              FormatDecodeRowOptions const& options);
  struct DecodeAlertPreview
  {
    QStringList queued;
    QStringList coalesced;
  };

  static DecodeAlertPreview previewDecodeAlerts (DecodeRules::BuiltinRuleSettings const& settings,
                                                  DecodedText const& decodedText,
                                                  DecodeClassification const& classification,
                                                  std::initializer_list<FormattedDecodeRow const *> panes,
                                                  bool displayDXCCEntity, bool muted,
                                                  bool muteMyCall = false);

  bool displayDecodedText(DecodedText const& decodedText, QString const& myCall, QString const& mode,
                          bool displayDXCCEntity, LogBook const& logBook,
                          QString const& currentBand=QString {}, bool ppfx=false, bool bCQonly=false,
                          bool haveFSpread = false, float fSpread = 0.0, bool bDisplayPoints=false,
                          int points=-99, QString distance = "", bool alertsMuted=false,
                          DecodeClassification const * classification = nullptr, bool showRow = true,
                          StateColors const& customRowColors = {}, bool queueAlerts = true,
                          std::function<void()> const& beforeRow = {}, bool muteMyCall = false);
  void displayTransmittedText(QString text, QString modeTx, qint32 txFreq, bool bFastMode,
                              double TRperiod, bool bSuperfox);
  void displayQSY(QString text);
  void displayHoundToBeCalled(QString t, bool bAtTop=false, QColor bg = QColor {}, QColor fg = QColor {});
  void setHighlightedHoundText(QString text);
  void new_period ();
  qint32 m_points;
  bool m_bDisplayPoints;

  Q_SIGNAL void selectCallsign (QString const& line, QString const& word,
                                Qt::KeyboardModifiers, QString const& clicked_token);
  Q_SIGNAL void selectStationWithoutTx (QString const& call, QString const& grid, QString const& mode,
                                        int frequency, int snr, unsigned timeSeconds);
  Q_SIGNAL void erased ();
  Q_SIGNAL void hideStationRequested (QString const& callsign, bool includePortable);
  Q_SIGNAL void unhideStationRequested (QString const& callsign);
  Q_SIGNAL void manageFiltersRequested ();

  void setHiddenStationQuery (std::function<bool (QString const&)> query);
  void setHiddenPortableQuery (std::function<bool (QString const&)> query);
  void setKnownPrefixResolver (std::function<bool (QString const&)> resolver);
  void showHideConfirmation (QString const& text,
                             QString const& secondaryLabel = {},
                             std::function<void ()> onSecondary = {},
                             std::function<void ()> onUndo = {});
  void dismissHideConfirmation ();

  Q_SLOT void insertText (QString const& text, QColor bg = QColor {}, QColor fg = QColor {}
                          , QString const& call1 = QString {}, QString const& call2 = QString {}, QTextCursor::MoveOperation location=QTextCursor::End);
  void insertStyledText (QString const&, Theme::TextStyle const&, QString const& call1 = {}, QString const& call2 = {},
                         QTextCursor::MoveOperation = QTextCursor::End);
  void highlight_callsign (QString const&, StateColors const&, bool last_period_only);
  void highlight_callsign (QString const&, Theme::Text, bool last_period_only);
  void highlight_displayed_callsign (QString const&, Theme::Text);
  void highlight_decoded_sender (QString const& message, int start, int length,
                                 QColor const& background, QColor const& foreground = {});
  void refreshThemeColors ();
  static QVector<int> message_positions_in_line (QString const& displayed, int payload_start, int payload_end,
                                                 QString const& message);
  static void setThemeSpanFormat (QTextCharFormat&, Theme::TextStyle const&);
  static void setThemeTextFormat (QTextBlockFormat&, QTextCharFormat&, Theme::TextStyle const&);
  Q_SLOT void clear ();
  Q_SLOT void erase ();
  Q_SLOT void scrollToLiveActivity ();
  Q_SLOT void highlight_callsign (QString const& callsign, QColor const& bg, QColor const& fg, bool last_period_only);
  Q_SLOT void highlight_decoded_matches (QString const& message, QList<HighlightingRules::HighlightMatch> const&);

private:
  void AudioAlerts();
  QTimer alertsTimer;
  void captureClick (QMouseEvent const *);
  void mousePressEvent (QMouseEvent *) override;
  void mouseDoubleClickEvent (QMouseEvent *) override;
  void contextMenuEvent (QContextMenuEvent *) override;
  void showContextMenu (QPoint const&);
  void resizeEvent (QResizeEvent *) override;
  bool eventFilter (QObject * watched, QEvent * event) override;

  bool decodesFromTop () const;
  bool stickyScrollEnabled () const;
  void extend_vertical_scrollbar (int min, int max);
  void scrollRangeChanged (int minimum, int maximum);
  void userScrolledTo (int position);
  void updateReturnToLiveButton ();
  void updateHideConfirmationStrip ();

  Configuration const * m_config;
  bool m_bPrincipalPrefix;
  QFont char_font_;
  QAction * erase_action_;
  enum class ClickState
  {
    None,
    Captured,
    Canceled,
  };
  QString pressed_line_;
  QString pressed_word_;
  QString pressed_token_;
  Qt::MouseButton pressed_button_;
  ClickState click_state_;

  struct DecodedRowData;
  void insertRow (QString const&, Theme::TextStyle const&, DecodedRowData const *,
                  QString const& call1 = {}, QString const& call2 = {},
                  QTextCursor::MoveOperation = QTextCursor::End);
  void highlightDisplayedText (QString const&, Theme::TextStyle const&, bool last_period_only);
  void highlightCall (QString const&, Theme::TextStyle const&, bool last_period_only);
  QVector<int> decoded_message_positions (QString const&) const;
  void highlight_decoded_span (QVector<int> const&, int start, int length, Theme::TextStyle const&,
                               bool authored_sender = false);
  QHash<QString, Theme::TextStyle> highlighted_calls_;
  bool high_volume_;
  bool sticky_scroll_enabled_;
  bool following_live_activity_;
  QMetaObject::Connection vertical_scroll_connection_;
  QMetaObject::Connection configuration_connection_;
  long long modified_vertical_scrollbar_max_;
  QToolButton * return_to_live_button_;
  QFrame * hide_confirmation_strip_;
  QLabel * hide_confirmation_label_;
  QToolButton * hide_confirmation_secondary_;
  QToolButton * hide_confirmation_undo_;
  QToolButton * hide_confirmation_close_;
  QTimer hide_confirmation_timer_;
  std::function<void ()> hide_confirmation_on_secondary_;
  std::function<void ()> hide_confirmation_on_undo_;
  std::function<bool (QString const&)> hidden_station_query_;
  std::function<bool (QString const&)> hidden_portable_query_;
  std::function<bool (QString const&)> known_prefix_resolver_;
  int live_scroll_position_;
  QTextCursor last_decoded_cursor_;
};

#endif // DISPLAYTEXT_H
