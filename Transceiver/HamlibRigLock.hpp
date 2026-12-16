#ifndef HAMLIB_RIG_LOCK_HPP_
#define HAMLIB_RIG_LOCK_HPP_

#include <hamlib/rig.h>

// Guard complete CAT transactions; some Hamlib split APIs do not lock themselves.
// Never hold this lock while joining audio workers or changing session attachment.
class HamlibRigLock final
{
public:
  explicit HamlibRigLock (RIG * rig)
    : rig_ {rig}
  {
    if (rig_) rig_lock (rig_, 1);
  }

  ~HamlibRigLock ()
  {
    if (rig_) rig_lock (rig_, 0);
  }

  HamlibRigLock (HamlibRigLock const&) = delete;
  HamlibRigLock& operator = (HamlibRigLock const&) = delete;

private:
  RIG * rig_;
};

template<typename Function, typename... Args>
auto hamlibRigCall (RIG * rig, Function function, Args... args)
{
  HamlibRigLock const lock {rig};
  return function (rig, args...);
}

#endif
