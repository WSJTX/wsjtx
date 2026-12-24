#ifndef IQ_HUNT_RUN_HPP__
#define IQ_HUNT_RUN_HPP__

#include <optional>
#include <string>
#include <vector>

// Command lines and output parsing for the secondary-mode decodes. Pure, so
// the options of each mode can be tested without starting a process.
namespace IqHuntRun
{
  enum class Mode {FT8, FT4, JT65, Q65, WSPR};

  struct Slot
  {
    Mode mode {Mode::FT8};
    char submode {'A'};               // JT65 A-C, Q65 A-F
    int period_s {15};                // Q65: 15, 30, 60, 120 or 300
  };

  // Period length of a slot in seconds (FT4 is 7.5), 120 for WSPR.
  double periodSeconds (Slot const&);

  // Arguments of jt9 for one period file; not for WSPR. `dir` is the job's own
  // directory (-a and -t), `mycall` is given when not empty (otherwise jt9 assumes K1ABC).
  std::vector<std::string> jt9Args (Slot const&, std::string const& dir, std::string const& wav,
                                    std::string const& mycall);

  // Arguments of wsprd for one period file; dial_mhz is the radio frequency of
  // the file's audio 0 Hz in MHz.
  std::vector<std::string> wsprdArgs (std::string const& dir, std::string const& wav, double dial_mhz);

  struct WsprSpot
  {
    std::string utc;                  // HHMM
    int snr {0};
    double dt {0.0};
    double freq_mhz {0.0};
    std::string call;
    std::string grid;                 // empty for a type 2 message
    int power_dbm {0};
  };

  // One line of ALL_WSPR.TXT: "yymmdd hhmm snr dt freq call [grid] power ...".
  std::optional<WsprSpot> parseWsprLine (std::string const& line);
}

#endif
