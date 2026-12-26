#ifndef HAMLIB_VFO_ROLE_STATE_HPP_
#define HAMLIB_VFO_ROLE_STATE_HPP_

#include <tuple>
#include <utility>

#include <hamlib/rig.h>

class HamlibVfoRoleState final
{
public:
  explicit HamlibVfoRoleState (rig_model_t model = RIG_MODEL_NONE) noexcept
    : fixed_rx_on_a_ {model == RIG_MODEL_K4}
  {
  }

  vfo_t rx_target () const noexcept
  {
    return fixed_rx_on_a_ ? RIG_VFO_A : RIG_VFO_CURR;
  }

  void reset () noexcept
  {
    reversed_ = false;
  }

  void observe_active_vfo (vfo_t active_vfo, bool split_ptt_active) noexcept
  {
    // Classic K4 split always receives on A. Hamlib can still report the
    // active transmit VFO B after PTT release, including from its cache.
    if (!fixed_rx_on_a_ && !split_ptt_active)
      {
        reversed_ = RIG_VFO_B == active_vfo;
      }
  }

  std::tuple<vfo_t, vfo_t> resolve (vfo_t rx_vfo, vfo_t tx_vfo) const noexcept
  {
    if (reversed_)
      {
        std::swap (rx_vfo, tx_vfo);
      }
    return std::make_tuple (rx_vfo, tx_vfo);
  }

  bool reversed () const noexcept
  {
    return reversed_;
  }

private:
  bool const fixed_rx_on_a_;
  bool reversed_ {false};
};

#endif
