#ifndef IQ_HUNT_QUEUE_HPP__
#define IQ_HUNT_QUEUE_HPP__

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

// Work queue of the secondary-mode ("hunt") decodes: earliest deadline first.
// A job's deadline is the end of its period plus one lateness budget; a job
// still waiting after its deadline is dropped and counted against its slot.
// Pure logic: the caller passes the current UTC, so tests need no clock.
class IqHuntQueue
{
public:
  struct Job
  {
    int slot {0};
    double period_start_utc {0.0};
    double period_s {0.0};
    std::uint64_t payload {0};        // the caller's handle to the audio
  };

  void setBudget (double seconds) {budget_s_ = seconds;}

  void add (Job const& job);

  // Removes the waiting jobs of one slot without counting them as dropped.
  void removeSlot (int slot, std::vector<std::uint64_t> * removed_payloads = nullptr);

  // Drops (and counts) every waiting job past its deadline, whether or not a process is free.
  void expire (double now_utc, std::vector<std::uint64_t> * dropped_payloads = nullptr);

  // The waiting job with the earliest deadline (ties: earlier period, then
  // slot). Jobs whose deadline has passed are removed first and counted.
  // Dropped payloads are appended to `dropped_payloads` when given, so the
  // caller can free their audio.
  std::optional<Job> take (double now_utc, std::vector<std::uint64_t> * dropped_payloads = nullptr);

  std::size_t pending () const {return jobs_.size ();}
  int dropped (int slot) const;
  int droppedTotal () const;
  // Sets every slot's count back to zero; the waiting jobs stay.
  void resetDropped () {dropped_.clear ();}

private:
  double deadline (Job const& j) const {return j.period_start_utc + j.period_s + budget_s_;}
  double budget_s_ {45.0};
  std::vector<Job> jobs_;
  std::map<int, int> dropped_;
};

#endif
