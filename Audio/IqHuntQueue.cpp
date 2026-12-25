#include "IqHuntQueue.hpp"

void IqHuntQueue::add (Job const& job)
{
  jobs_.push_back (job);
}

void IqHuntQueue::expire (double now_utc, std::vector<std::uint64_t> * dropped_payloads)
{
  for (auto it = jobs_.begin (); it != jobs_.end ();)
    {
      if (deadline (*it) < now_utc)
        {
          ++dropped_[it->slot];
          if (dropped_payloads) dropped_payloads->push_back (it->payload);
          it = jobs_.erase (it);
        }
      else
        {
          ++it;
        }
    }
}

void IqHuntQueue::removeSlot (int slot, std::vector<std::uint64_t> * removed_payloads)
{
  for (auto it = jobs_.begin (); it != jobs_.end ();)
    {
      if (it->slot == slot)
        {
          if (removed_payloads) removed_payloads->push_back (it->payload);
          it = jobs_.erase (it);
        }
      else
        {
          ++it;
        }
    }
}

std::optional<IqHuntQueue::Job> IqHuntQueue::take (double now_utc,
                                                   std::vector<std::uint64_t> * dropped_payloads)
{
  expire (now_utc, dropped_payloads);
  if (jobs_.empty ()) return std::nullopt;
  auto best = jobs_.begin ();
  for (auto it = jobs_.begin () + 1; it != jobs_.end (); ++it)
    {
      double const a = deadline (*it), b = deadline (*best);
      if (a < b
          || (a == b && (it->period_start_utc < best->period_start_utc
                         || (it->period_start_utc == best->period_start_utc && it->slot < best->slot))))
        best = it;
    }
  Job const job = *best;
  jobs_.erase (best);
  return job;
}

int IqHuntQueue::dropped (int slot) const
{
  auto it = dropped_.find (slot);
  return it == dropped_.end () ? 0 : it->second;
}

int IqHuntQueue::droppedTotal () const
{
  int n = 0;
  for (auto const& kv : dropped_) n += kv.second;
  return n;
}
