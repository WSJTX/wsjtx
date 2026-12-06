#ifndef DIRECT_HAMLIB_RECOVERY_HPP_
#define DIRECT_HAMLIB_RECOVERY_HPP_

#include <array>
#include <QtGlobal>

// Scheduling uses elapsed monotonic milliseconds supplied by the owner.
class DirectHamlibRecovery
{
public:
  static constexpr int maximumAttempts {10};
  bool active () const { return active_; }
  bool paused () const { return paused_; }
  int attempts () const { return attempts_; }
  qint64 remaining (qint64 now) const
  {
    return due_ < 0 ? -1 : qMax<qint64> (0, due_ - (paused_ ? paused_at_ : now));
  }
  void begin () { active_ = true; attempts_ = 0; due_ = -1; healthy_since_ = -1; }
  void cancel () { active_ = false; due_ = -1; healthy_since_ = -1; }
  bool schedule (qint64 now)
  {
    healthy_since_ = -1;
    if (attempts_ == maximumAttempts) return false;
    static constexpr std::array<int, maximumAttempts> delays {{1, 2, 4, 8, 16, 30, 30, 30, 30, 30}};
    due_ = (paused_ ? paused_at_ : now) + 1000 * delays[attempts_];
    return true;
  }
  bool dispatch (qint64 now)
  {
    if (!active_ || paused_ || due_ < 0 || now < due_) return false;
    due_ = -1;
    ++attempts_;
    return true;
  }
  void pause (bool on, qint64 now)
  {
    if (on == paused_) return;
    if (on) paused_at_ = now;
    else
      {
        auto const elapsed = now - paused_at_;
        if (due_ >= 0) due_ += elapsed;
        if (healthy_since_ >= 0) healthy_since_ += elapsed;
      }
    paused_ = on;
  }
  bool healthy (bool on, qint64 now)
  {
    if (!on) { healthy_since_ = -1; return false; }
    if (paused_) return false;
    if (healthy_since_ < 0) healthy_since_ = now;
    return now - healthy_since_ >= 10000;
  }

private:
  bool active_ {false};
  bool paused_ {false};
  int attempts_ {0};
  qint64 due_ {-1};
  qint64 healthy_since_ {-1};
  qint64 paused_at_ {0};
};

#endif
