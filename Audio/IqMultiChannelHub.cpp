#include "IqMultiChannelHub.hpp"

#include <utility>

namespace
{
  // About ten seconds of the stream
  std::size_t max_queued (int rate_hz)
  {
    return static_cast<std::size_t> (rate_hz) * 10;
  }
}

IqMultiChannelHub& IqMultiChannelHub::instance ()
{
  static IqMultiChannelHub hub;
  return hub;
}

IqMultiChannelHub::~IqMultiChannelHub ()
{
  {
    std::lock_guard<std::mutex> lock {mutex_};
    stop_ = true;
  }
  wake_.notify_all ();
  if (thread_.joinable ()) thread_.join ();
}

void IqMultiChannelHub::setPlan (std::vector<double> offsets, double period_s, PeriodSink sink)
{
  setGroupPlan (0, std::move (offsets), period_s, std::move (sink));
}

bool IqMultiChannelHub::anyOffsets () const
{
  for (auto const& g : groups_) if (!g.offsets.empty ()) return true;
  return false;
}

void IqMultiChannelHub::setGroupPlan (int group, std::vector<double> offsets, double period_s,
                                      PeriodSink sink)
{
  if (group < 0 || group >= max_groups) return;
  {
    std::unique_lock<std::mutex> lock {mutex_};
    Group& g = groups_[group];
    bool const was_off = g.offsets.empty () && !g.sink;
    bool const changed = offsets != g.offsets || period_s != g.period_s;
    g.offsets = std::move (offsets);
    g.period_s = period_s;
    g.sink = std::move (sink);
    if (!g.sink) ++g.turned_off;
    if (changed) ++g.version;
    if (g.offsets.empty () && thread_.joinable ()) release_rx_ = true;
    if (!anyOffsets ())
      {
        queue_.clear ();
        queued_samples_ = 0;
      }
    if (g.offsets.empty () == false && !thread_.joinable ())
      {
        stop_ = false;
        thread_ = std::thread {[this] {run ();}};
      }
    // Turning a group off: its sink may be running on the hub thread, and when this returns
    // it is not. The hub thread looks at the group again before each call, so none follows.
    // (A new plan does not wait. A group that was already off has no sink to wait for.)
    if (!g.sink && !was_off) idle_.wait (lock, [this, group] {return sink_group_ != group;});
  }
  wake_.notify_all ();
}

void IqMultiChannelHub::restart (int rate_hz)
{
  std::lock_guard<std::mutex> lock {mutex_};
  rate_hz_ = IqStreamRate::validOrDefault (rate_hz);
  queue_.clear ();
  queued_samples_ = 0;
  for (auto& g : groups_) ++g.version;
}

void IqMultiChannelHub::feed (std::complex<float> const * iq, std::size_t count,
                              IqReceivePipeline::Read const& read)
{
  {
    std::lock_guard<std::mutex> lock {mutex_};
    if (!count || !anyOffsets ()) return;
    if (queued_samples_ + count > max_queued (rate_hz_))
      {
        // too far behind: what is queued is lost, so the channels start afresh
        queue_.clear ();
        queued_samples_ = 0;
        for (auto& g : groups_) ++g.version;
      }
    Item item;
    item.iq.assign (iq, iq + count);
    item.read = read;
    item.rate_hz = rate_hz_;
    queue_.push_back (std::move (item));
    queued_samples_ += count;
  }
  wake_.notify_one ();
}

void IqMultiChannelHub::run ()
{
  struct State
  {
    IqMultiChannelRx rx;
    unsigned version {0};
    bool have {false};
  };
  State states[max_groups];
  for (;;)
    {
      Item item;
      Group snap[max_groups];
      {
        std::unique_lock<std::mutex> lock {mutex_};
        wake_.wait (lock, [this] {return stop_ || !queue_.empty () || release_rx_;});
        if (stop_) return;
        if (release_rx_)
          {
            // a plan was emptied: free that group's channel buffers (a period or more of
            // audio per channel) now, since no item need arrive to do it
            release_rx_ = false;
            for (int k = 0; k < max_groups; ++k)
              {
                if (groups_[k].offsets.empty () && states[k].have)
                  {
                    states[k].rx = IqMultiChannelRx {};
                    states[k].have = false;
                  }
              }
          }
        if (queue_.empty ()) continue;
        item = std::move (queue_.front ());
        queue_.pop_front ();
        queued_samples_ -= item.iq.size ();
        for (int k = 0; k < max_groups; ++k) snap[k] = groups_[k];
      }
      for (int k = 0; k < max_groups; ++k)
        {
          Group& g = snap[k];
          State& s = states[k];
          if (g.offsets.empty ())
            {
              if (s.have)
                {
                  s.rx = IqMultiChannelRx {};
                  s.have = false;
                }
              continue;
            }
          if (!s.have || g.version != s.version)
            {
              s.rx = IqMultiChannelRx {item.rate_hz};
              s.rx.setPeriod (g.period_s);
              s.rx.setOffsets (g.offsets);
              s.version = g.version;
              s.have = true;
            }
          s.rx.setGainDb (gain_db_.load ());
          s.rx.push (item.iq.data (), item.iq.size (), item.read);
          for (auto& p : s.rx.takePeriods ())
            {
              if (!g.sink) continue;
              {
                std::lock_guard<std::mutex> lock {mutex_};
                if (groups_[k].turned_off != g.turned_off) break;   // turned off since the snapshot was taken
                sink_group_ = k;                // setGroupPlan waits for the end of this call
              }
              struct Idle
              {
                IqMultiChannelHub& hub;
                ~Idle ()
                {
                  {
                    std::lock_guard<std::mutex> lock {hub.mutex_};
                    hub.sink_group_ = -1;
                  }
                  hub.idle_.notify_all ();
                }
              } idle {*this};
              g.sink (std::move (p), s.rx.offsets ());
            }
        }
    }
}
