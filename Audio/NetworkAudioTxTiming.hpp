#ifndef NETWORK_AUDIO_TX_TIMING_HPP_
#define NETWORK_AUDIO_TX_TIMING_HPP_

#include <chrono>
#include <cstdint>

// Sender deadlines estimate a fixed-rate consumer; they do not measure its FIFO.
struct NetworkAudioTxTiming
{
  using Clock = std::chrono::steady_clock;
  static constexpr int finish_timeout_ms = 3000;
  static bool validLead (int ms) {return ms == 0 || ms == 100 || ms == 200;}
  static std::chrono::nanoseconds duration (std::int64_t frames, int rate)
  {
    return std::chrono::seconds {frames / rate}
      + std::chrono::nanoseconds {1000000000LL * (frames % rate) / rate};
  }
  static Clock::time_point deadline (Clock::time_point epoch,
                                    std::int64_t firstFrame, int rate, int leadMs)
  {
    if (firstFrame * 1000 < std::int64_t {leadMs} * rate)
      return epoch + std::chrono::milliseconds {40};
    return epoch + duration (firstFrame, rate);
  }
};

#endif
