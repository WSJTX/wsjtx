#ifndef IQ_HUNT_SLOTS_HPP__
#define IQ_HUNT_SLOTS_HPP__

#include <optional>
#include <vector>

// Pure helpers for the secondary-mode "hunt slots" of the IQ window: which
// Working Frequencies entry a slot uses and where its channels sit in the IQ
// stream. No Qt types, so the rules are testable without the GUI.
namespace IqHuntSlots
{
  // One row of the Working Frequencies table, reduced to what the rule needs.
  // region: 0 = all regions, otherwise the station's IARU region number.
  struct Entry
  {
    double frequency_hz;
    int mode;
    int region;
    bool preferred;
    bool in_band;               // the row belongs to the band being hunted
  };

  // Entry for `mode` in the band: rows for the station's region come first,
  // then the all-regions rows; within the chosen group a preferred row wins,
  // else the first. region_of_station 0 (unknown) uses the all-regions rows.
  std::optional<double> pickFrequency (std::vector<Entry> const& table, int mode,
                                       int region_of_station);

  constexpr double channel_pitch_hz = 3000.0;

  // A channel's decoded band is 200 to 4800 Hz above its zero. One that does not fit the stream is moved
  // toward the centre by the least that makes it fit, as long as that is no more than this: at least 2000
  // Hz of the wanted 4600 Hz stays inside the stream, and the rest of it is not in the stream anyway.
  constexpr double max_slide_hz = 2600.0;

  // Zero offsets (relative to the IQ center) of `channels` channels for a slot
  // whose table frequency is table_hz while the IQ center is centre_hz. The
  // first channel has the table frequency as its audio 0 Hz; further
  // ones step upward by channel_pitch_hz. A channel that does not fit the stream
  // is slid toward the centre by at most max_slide (0: not at all) and is left
  // out when more would be needed; two channels that end on the same zero (only
  // possible with a larger max_slide than max_slide_hz) are listed once. Empty when no channel
  // remains (the slot is unavailable). slide_hz, when given, receives the largest slide made.
  // previous_rf holds the radio frequencies of the zeros of the last plan of this slot: a
  // slid channel keeps one of them while it still fits and is within max_slide of where the
  // channel belongs, so that a small move of the IQ center does not change the plan.
  std::vector<double> slotZeroOffsets (double table_hz, double centre_hz, int channels,
                                       int input_rate_hz, double usable_fraction,
                                       double max_slide = 0.0, double * slide_hz = nullptr,
                                       std::vector<double> const& previous_rf = {});

  // A slot placed in the stream: its table frequency and the channels' zero
  // offsets (empty when the slot does not fit the stream).
  struct Placement
  {
    double table_hz;
    std::vector<double> zero_offsets;
    double slide_hz {0.0};      // the largest slide made to fit the stream
  };

  // pickFrequency followed by slotZeroOffsets; nullopt when the band has no
  // entry for the mode.
  std::optional<Placement> place (std::vector<Entry> const& table, int mode, int region_of_station,
                                  double centre_hz, int channels, int input_rate_hz,
                                  double usable_fraction, double max_slide = 0.0,
                                  std::vector<double> const& previous_rf = {});

  // Where the dial goes when a decoded signal is double clicked, and the audio
  // frequency it then has. low_hz..high_hz is the audio range the main decoder
  // reads in the mode. ok is false when no dial puts the signal in that range.
  struct DialTarget
  {
    bool ok {false};
    double dial_hz {0.0};
    int audio_hz {0};
  };

  constexpr double retune_margin_hz = 100.0;

  // A signal of the main window's mode that the main decoder does not read:
  // the smallest dial change that puts it retune_margin_hz inside the nearer
  // edge of the range (the middle of a range narrower than twice the margin).
  DialTarget wideDial (double rf_hz, double dial_hz, double low_hz, double high_hz);

  // A signal heard by a slot of table frequency table_hz: the table frequency
  // itself when the signal is in range of it, else the table frequency moved up
  // by whole channel steps, as few as put it in range. A signal below the range,
  // and one for which no step lands in a range narrower than a step, fall back
  // to wideDial from the table frequency.
  DialTarget slotDial (double rf_hz, double table_hz, double low_hz, double high_hz);
}

#endif
