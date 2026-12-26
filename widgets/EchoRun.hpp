#ifndef ECHO_RUN_HPP
#define ECHO_RUN_HPP

class EchoRun
{
public:
  void transmitted () { transmitted_ = true; }
  void reset () { transmitted_ = false; }

  // Enable Tx can go off before the last reflected signal is measured.
  bool useOwnPath (bool autoTx) const { return autoTx || transmitted_; }

  bool finishMeasurement (bool autoTx)
  {
    if (autoTx || !transmitted_) return false;
    reset ();
    return true;
  }

private:
  bool transmitted_ = false;
};

#endif
