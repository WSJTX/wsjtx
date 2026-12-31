// -*- Mode: C++ -*-
#ifndef IQ_WATERFALL_HPP__
#define IQ_WATERFALL_HPP__

#include <deque>
#include <functional>
#include <utility>
#include <vector>

#include <QElapsedTimer>
#include <QHash>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "Audio/IqSpectrum.hpp"
#include "Audio/IqStreamRate.hpp"
#include "WaterfallCalls.hpp"

class QCheckBox;
class QComboBox;
class QLabel;
class QSettings;
class QSlider;
class QDoubleSpinBox;
class QSpinBox;

// Waterfall of the radio's whole IQ stream (half the stream rate each side of the IQ
// centre), beside the Wide Graph, which only shows the 12 kHz decoder audio.
//
// The newest row is at the top. The view is centred on the dial, held inside
// the IQ stream, and its span is chosen with the Span box or Ctrl+wheel. The
// frequency resolution is chosen separately: 0.5 Hz bins (a row every 2 s)
// show weak steady carriers, 2.9 Hz (as QMAP uses) and 5.9 Hz bins refresh
// every third of a second for signals whose tone changes quickly.
//
// Colours: a palette, a zero (the level shown as the bottom colour) and a
// range (dB from the bottom colour to the top one). With Auto zero the zero
// follows the noise floor of the newest row.
//
// Marked: the dial, and the band the decoder reads (dial + 200 to 5000 Hz).
//
// What the operator sets is saved in the settings given and restored.
class IqWaterfall : public QWidget
{
  Q_OBJECT

public:
  explicit IqWaterfall (QSettings * settings, QWidget * parent = nullptr);

  // dial_hz: the application's dial frequency (RF Hz).
  Q_SLOT void addRow (IqSpectrumRow const& row, double dial_hz);

  double spanHz () const {return span_hz_;}
  void setSpanHz (double hz);

  // False once the rig is no longer a radio IQ rig: the window is closed and its controls, which
  // retune the rig and choose its antennas, are disabled until the rig is one again.
  void setRadioIqActive (bool active);

  // Receive antenna chosen in the window: 1 to 6 (ANT1, ANT2, RX A, XVTR A, RX B, XVTR B).
  // setRxAntenna does not emit rxAntennaChosen.
  int rxAntenna () const;
  void setRxAntenna (int antenna);
  Q_SIGNAL void rxAntennaChosen (int antenna);

  // Transmit antenna: the box lists the four ports a Flex can transmit on (ANT1, ANT2, XVTR A, XVTR B),
  // numbered as the receive ports (1, 2, 4, 6). showTxAntenna shows a port (0: none known) without
  // emitting txAntennaChosen; confirmed false marks the box as waiting for the operator.
  void showTxAntenna (int port, bool confirmed);
  Q_SIGNAL void txAntennaChosen (int port);

  // A decoded FT8/FT4 message: marks the sending call at its RF frequency
  // (dial_hz + audio_hz, the lowest tone), as the Wide Graph labels do, for
  // two periods and a little. destination, sender and cq are the fields of
  // the decoded message.
  // line is the decoded line, to start a QSO from the label.
  void callUpdate (QString const& destination, QString const& sender, bool cq,
                   double audio_hz, double dial_hz, double period_s, QString const& my_call,
                   QString const& line, double width_hz);

  // A double click elsewhere in the plot: decode again, as in the Wide Graph.
  Q_SIGNAL void decodeAgainRequested ();

  // A double click on a call label: line is its decoded line.
  Q_SIGNAL void callDoubleClicked (QString const& line, Qt::KeyboardModifiers modifiers);
  void clearCalls ();
  void removeCallLabels (std::function<bool (QString const&, WaterfallCalls::Kind)> const&);
  void removeCallLabelsWhere (std::function<bool (QString const&, WaterfallCalls::Kind, QString const&)> const&);
  // Removes the labels whose decoded line drop () accepts.
  void clearCallsWhere (std::function<bool (QString const& line)> const& drop);

  // The Rx and Tx audio frequencies, drawn as in the Wide Graph: green bars
  // from Rx to Rx + width, red bars for Tx starting tx_offset_hz from the Tx
  // frequency. A negative width draws no bars.
  void setAudioMarks (double rx_hz, double tx_hz, double rx_width_hz, double tx_width_hz,
                      double tx_offset_hz);

  // The mouse wheel over the window asks to move the dial by this many Hz
  // (positive: up the band).
  Q_SIGNAL void tuneRequested (double delta_hz);

  // RF frequency under horizontal pixel x of the last row drawn; 0 before
  // any row has arrived.
  double rfAt (int x) const;

  // What a click sets, as in the Wide Graph: a left click the Rx audio
  // frequency, Shift+left (or right) click the Tx audio frequency, and
  // Ctrl+left click both.
  enum class Target {Rx, Tx, Both};

  // A click on the waterfall or the axis; rf_hz is the RF frequency under
  // the pointer. A click that would move the dial (outside the decoder audio range) is sent
  // only after the double-click interval, and not at all when it turns out to be the first
  // half of a double click or when it is on a call label (a double click on that sets up the
  // QSO); the second release of a double click is never a click.
  Q_SIGNAL void frequencyClicked (double rf_hz, IqWaterfall::Target target);

  // Decoding the whole displayed span (FT8, JT65 and Q65, in 12 kHz
  // channels): a check box and the most channels the machine may spend on it.
  // viewRangeRelCentre gives the displayed span relative to the IQ center.
  bool wideDecode () const;
  int maxChannels () const;
  // The radio's IQ stream rate chosen here (see IqStreamRate). The spans, the channel limit and
  // the usable band follow it; a change is announced so the stream can be restarted at the new rate.
  int streamRateHz () const {return rate_hz_;}
  // The rate of the newest spectrum row: what the stream carries now, which differs from the
  // chosen rate until the stream is reopened. The chosen rate before any row has come.
  int runningRateHz () const;
  Q_SIGNAL void streamRateChanged (int rate_hz);
  // The operator entered an IQ center (Hz); 0 asks for the center to follow the dial. Enter in the
  // box asks even for the value it already shows, which holds the center where it is; Enter on a
  // blank box asks for 0.
  Q_SIGNAL void centerRequested (double hz);
  double centreHz () const {return centre_hz_;}
  void viewRangeRelCentre (double& lo_hz, double& hi_hz) const {view_range (lo_hz, hi_hz);}
  // False (with the reason as the tooltip) when the mode cannot be decoded this way.
  void setWideDecodeAvailable (bool available, QString const& why);
  Q_SIGNAL void wideDecodeChanged ();
  // The parts of the span that are decoded (low, high; relative to the IQ center); the rest is
  // darkened. With on false (Wide decode not running) nothing is darkened.
  void setWideCoverage (bool on, std::vector<std::pair<double, double>> const& ranges = {});

  // A widget shown along the bottom of the window (the other-modes list); the
  // plot gives up that much height. The window takes ownership.
  void setBottomPanel (QWidget * panel);
  static constexpr int panel_height = 200;   // the starting height; drag the grey bar above it to change

  // Writes span, resolution, colours, antenna, Wide decode, channel limit, panel height and geometry to the settings.
  void saveSettings ();

protected:
  void paintEvent (QPaintEvent *) override;
  void resizeEvent (QResizeEvent *) override;
  void wheelEvent (QWheelEvent *) override;
  void mousePressEvent (QMouseEvent *) override;
  void mouseMoveEvent (QMouseEvent *) override;
  void mouseReleaseEvent (QMouseEvent *) override;
  void mouseDoubleClickEvent (QMouseEvent *) override;
  void leaveEvent (QEvent *) override;
  void hideEvent (QHideEvent *) override;
  bool eventFilter (QObject *, QEvent *) override;

private:
  // Lower and upper frequency of the view relative to the IQ center.
  void view_range (double& lo, double& hi) const;
  void layout_controls ();
  void update_colour_controls ();
  void show_idle_readout ();
  void apply_stream_rate (int rate_hz);    // rebuilds the span list and the channel limit for a rate
  QRect plot_rect () const;
  int panel_now () const;                  // the list's height in this window (the saved height, limited to what fits)

  // Rows of the chosen resolution, newest first, or the nearest one that has
  // data.
  std::deque<IqSpectrumRow> const& rows () const;
  static int tier_of_bin_hz (double bin_hz);
  void apply_span (double hz);             // the span this rate can show nearest to hz

  QSettings * settings_;
  QComboBox * span_box_;
  QComboBox * res_box_;
  QComboBox * rate_box_;
  QComboBox * antenna_box_;
  QComboBox * tx_antenna_box_;
  QComboBox * palette_box_;
  QSlider * zero_slider_;
  QSlider * range_slider_;
  QLabel * zero_label_;
  QLabel * range_label_;
  QLabel * zero_title_;
  QLabel * range_title_;
  QCheckBox * auto_zero_box_;
  QCheckBox * calls_box_;
  QCheckBox * wide_box_;
  QSpinBox * channels_box_;
  QDoubleSpinBox * center_box_;      // the IQ center in MHz; typing sets it, 0 = follow the dial
  int center_emits_ {0};             // centerRequested signals sent from valueChanged
  int center_digits_ {2};            // whole-MHz digits the box was laid out for
  int readout_need_ {0};             // the readout width it was laid out for
  double sizing_mhz () const;        // the larger of dial and centre, kept within the box's range
  int center_digits () const;        // whole-MHz digits the dial and the centre now need, at least 2
  int readout_width_needed () const; // the widest text the readout can show for this dial
  QLabel * readout_;
  QWidget * panel_ {nullptr};
  int panel_h_ {panel_height};
  static constexpr int panel_handle = 6;
  bool dragging_panel_ {false};
  bool on_panel_handle (int y) const;
  struct Marker
  {
    double rf_hz {0.0};                    // lowest tone
    double width_hz {0.0};
    WaterfallCalls::Kind kind {WaterfallCalls::Kind::Other};
    qint64 until_ms {0};
    QString line;                          // the decoded line
  };
  QHash<QString, Marker> markers_;         // by call
  struct LabelBox                          // a label as last painted
  {
    QRect box;
    double rf_hz {0.0};                    // its signal's lowest tone
    QString line;
    QString call;
  };
  QVector<LabelBox> label_boxes_;
  LabelBox const * label_at (QPoint const& pos) const;
  double rx_audio_hz_ {0.0};
  double tx_audio_hz_ {0.0};
  double rx_width_hz_ {-1.0};
  double tx_width_hz_ {-1.0};
  double tx_offset_hz_ {0.0};
  int wheel_remainder_ {0};
  QElapsedTimer wheel_timer_;
  struct PendingClick
  {
    double rf_hz {0.0};
    Target target {Target::Rx};
  };
  PendingClick pending_click_;
  QTimer click_timer_;                     // a click that moves the dial waits to see if a second follows
  bool swallow_release_ {false};           // the release that ends a double click
  int rate_hz_ {IqStreamRate::default_hz};
  int running_rate_hz_ {0};                // the rate of the newest row, 0 before the first
  std::vector<double> spans_;              // widest first; those that fit the usable band at rate_hz_
  double span_hz_ {80000.0};               // what is shown: span_wanted_ cut to what rate_hz_ offers
  double span_wanted_ {80000.0};           // what the user chose, kept while a lower rate cannot show it
  int channels_wanted_ {24};               // likewise for the channel limit
  bool applying_rate_ {false};
  double dial_hz_ {0.0};
  double centre_hz_ {0.0};
  bool wide_covered_ {false};
  std::vector<std::pair<double, double>> wide_ranges_;
  double bottom_db_ {-120.0};              // the zero in use at the last paint
  static constexpr int tiers = 3;
  int tier_ {2};                           // resolution: 0 fast .. 2 fine
  std::deque<IqSpectrumRow> tier_rows_[tiers];
  std::size_t max_rows_ {400};
};

#endif
