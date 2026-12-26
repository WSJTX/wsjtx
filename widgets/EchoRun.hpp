#ifndef ECHO_RUN_HPP
#define ECHO_RUN_HPP

class EchoRun
{
public:
  void transmitted () { state_ = State::AwaitingReturn; }
  void reset () { state_ = State::Idle; }

  // Enable Tx can go off before the last reflected signal is measured.
  bool useOwnPath (bool autoTx) const { return autoTx || state_ == State::AwaitingReturn; }

  bool finishMeasurement (bool autoTx)
  {
    if (state_ != State::AwaitingReturn) return false;
    state_ = State::Measured;
    return !autoTx && stopIfMeasured ();
  }

  bool stopIfMeasured ()
  {
    if (state_ != State::Measured) return false;
    reset ();
    return true;
  }

private:
  enum class State { Idle, AwaitingReturn, Measured };
  State state_ {State::Idle};
};

#endif
