#include "IqTimeAnchor.hpp"

#include <algorithm>
#include <cmath>

void IqTimeAnchor::reset ()
{
  have_first_ = false;
  rejected_ = 0;
  first_offset_ = 0.0;
  zero_utc_ = 0.0;
  window_.clear ();
}

bool IqTimeAnchor::addRead (double elapsed_s, double host_utc_s)
{
  double const offset = host_utc_s - elapsed_s;
  if (!have_first_)
    {
      have_first_ = true;
      first_offset_ = offset;
    }
  else if (std::fabs (offset - first_offset_) > reject_s_)
    {
      if (rejected_ == 0 || std::fabs (offset - rejected_offset_) > reject_s_)
        {
          rejected_ = 0;
          rejected_offset_ = offset;
          rejected_elapsed_ = elapsed_s;
        }
      if (++rejected_ < reseed_after_ || elapsed_s - rejected_elapsed_ < reseed_span_s_) return false;
      // the readings that disagree with the accepted ones agree with each other
      first_offset_ = offset;
      window_.clear ();
    }
  rejected_ = 0;

  window_.push_back ({elapsed_s, offset});
  while (window_.front ().elapsed < elapsed_s - window_s_) window_.pop_front ();

  double smallest = window_.front ().offset;
  for (auto const& r : window_) smallest = std::min (smallest, r.offset);
  zero_utc_ = smallest;
  return true;
}
