#ifndef DECODE_HIGHLIGHTING_MODEL_HPP_
#define DECODE_HIGHLIGHTING_MODEL_HPP_

#include <QAbstractListModel>

#include "widgets/Theme.hpp"
#include <QBrush>
#include <QColor>
#include <QList>

#include <vector>

#include "qt_helpers.hpp"
#include "pimpl_h.hpp"

class QObject;
class QFont;
class QDataStream;
class QDebug;
class QTextBlockFormat;
class QTextCharFormat;
class QTextCursor;

class DecodeHighlightingModel final
  : public QAbstractListModel
{
  Q_OBJECT
public:
  enum class Highlight : char {CQ, MyCall, Tx, DXCC, DXCCBand, Grid, GridBand, Call, CallBand
                               , Continent, ContinentBand, CQZone, CQZoneBand, ITUZone, ITUZoneBand
                               , LotW};
  Q_ENUM (Highlight)
  static QString highlight_name (Highlight h);

  struct HighlightInfo final
  {
    Highlight type_;
    bool enabled_;
    QBrush foreground_;
    QBrush background_;
    QString toString () const;
  };
  using HighlightItems = QList<HighlightInfo>;

  struct ResolvedHighlight final
  {
    Highlight type_;
    QColor background_;
    QColor foreground_;
    std::optional<Highlight> background_source_ {};
    std::optional<Highlight> foreground_source_ {};
    bool background_factory_ {};
    bool foreground_factory_ {};
  };
  using HighlightTypes = std::vector<Highlight>;

  struct HighlightColors final
  {
    Highlight type_;
    QBrush foreground_;
    QBrush background_;
  };
  using ColorPreset = QList<HighlightColors>;

  explicit DecodeHighlightingModel (QObject * parent = 0);
  ~DecodeHighlightingModel();

  // access to raw items and default items
  static HighlightItems const& default_items ();
  static HighlightItems const& default_items2 ();
  static ColorPreset const& default_color_preset ();
  static ColorPreset const& default2_color_preset ();
  static ColorPreset const& red_green_color_vision_preset ();
  static ColorPreset const& blue_yellow_color_vision_preset ();
  static ColorPreset const& high_contrast_color_preset ();
  static ColorPreset const& dark_shack_color_preset ();
  static ColorPreset const& solarized_color_preset ();
  static ColorPreset const& monochrome_color_preset ();
  static ResolvedHighlight resolve_colors (HighlightItems const&, HighlightTypes const&,
                                           QColor background, QColor foreground);
  static ResolvedHighlight resolve_colors (HighlightItems const&, HighlightTypes const&, ResolvedHighlight const&);
  static Theme::TextStyle presentation (HighlightInfo const&);
  static Theme::TextStyle presentation (ResolvedHighlight const&, std::optional<Theme::Text> role = {});
  static Theme::TextStyle compose_row_style (ResolvedHighlight const&,
                                             QColor const& custom_background = {},
                                             QColor const& custom_foreground = {},
                                             std::optional<Theme::Text> role = {});
  static void apply_row_format (QTextBlockFormat&, QTextCharFormat&, Theme::TextStyle const&);
  static void apply_span_format (QTextCharFormat&, Theme::TextStyle const&);
  static QVector<int> message_positions_in_line (QString const& displayed, int payload_start, int payload_end,
                                                 QString const& message);
  static bool select_message_span (QTextCursor&, QVector<int> const& positions, int start, int length,
                                   int offset = 0);
  HighlightItems const& items () const;
  void items (HighlightItems const&);
  bool matches_color_preset (ColorPreset const&) const;
  bool apply_color_preset (ColorPreset const&);

  void set_font (QFont const&);

  enum DefaultRoles {TypeRole = Qt::UserRole, EnabledDefaultRole, ForegroundDefaultRole, BackgroundDefaultRole};

private:
  // implement the QAbstractListModel interface
  int rowCount (QModelIndex const& parent = QModelIndex()) const override;
  QVariant data (QModelIndex const&, int role) const override;
  QVariant headerData (int section, Qt::Orientation, int role = Qt::DisplayRole) const override;
  Qt::ItemFlags flags (QModelIndex const&) const override;
  bool setData (QModelIndex const& index, QVariant const& value, int role) override;
  Qt::DropActions supportedDropActions () const override;
  bool insertRows (int row, int count, QModelIndex const& parent = QModelIndex {}) override;
  bool removeRows (int row, int count, QModelIndex const& parent = QModelIndex {}) override;
  QMap<int, QVariant> itemData (QModelIndex const&) const override;

  class impl;
  pimpl<impl> m_;
};

bool operator == (DecodeHighlightingModel::HighlightInfo const&, DecodeHighlightingModel::HighlightInfo const&);

QDataStream& operator << (QDataStream&, DecodeHighlightingModel::HighlightInfo const&);
QDataStream& operator >> (QDataStream&, DecodeHighlightingModel::HighlightInfo&);

#if !defined (QT_NO_DEBUG_STREAM)
QDebug operator << (QDebug, DecodeHighlightingModel::HighlightInfo const&);
#endif

ENUM_QDATASTREAM_OPS_DECL (DecodeHighlightingModel, Highlight);
ENUM_CONVERSION_OPS_DECL (DecodeHighlightingModel, Highlight);

Q_DECLARE_METATYPE (DecodeHighlightingModel::HighlightInfo);
Q_DECLARE_METATYPE (DecodeHighlightingModel::HighlightItems);

#endif
