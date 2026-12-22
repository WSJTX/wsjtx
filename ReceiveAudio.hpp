#ifndef RECEIVE_AUDIO_HPP
#define RECEIVE_AUDIO_HPP

#include "commons.h"
#include "DecDataMutex.hpp"
#include <QMetaType>
#include <QMutexLocker>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

struct ReceiveAudioSourceState
{
  quint64 epoch = 0;
  int frames = 0;
};

struct ReceiveAudioBlock
{
  quint64 epoch;
  int start;
  int periodFrames;
  qint64 periodStartUtcMs = 0;
  // Local input uses the detector's rollover clock without positioning its samples.
  qint64 localPeriodStartUtcMs = 0;
  bool estimatedTiming = false;
  std::vector<short> samples;
  std::shared_ptr<ReceiveAudioSourceState const> source;
  int silentPrefix = 0;
  int end () const { return silentPrefix ? silentPrefix : start + int (samples.size ()); }
  int sourceFrames () const { return source ? source->frames : 0; }
};
using ReceiveAudio = std::shared_ptr<ReceiveAudioBlock const>;
Q_DECLARE_METATYPE (ReceiveAudio)

inline std::atomic<quint64>& receiveAudioEpochCounter ()
{
  static std::atomic<quint64> counter {0};
  return counter;
}

// Producer methods are called under dec_data_mutex. Each receive backend owns
// independent staging storage; queued blocks retain source freshness state.
class ReceiveAudioProducer
{
public:
  ReceiveAudioProducer ()
    : data_ {new dec_data_t {}}
    , source_ {std::make_shared<ReceiveAudioSourceState> ()}
  {
  }

  dec_data_t& data () { return *data_; }
  int frames () const { return source_->frames; }
  int capturedEnd () const { return capturedEnd_; }

  void setLocalPeriodStart (qint64 startUtcMs) {localPeriodStartUtcMs_ = startUtcMs;}

  void setPeriodTiming (qint64 startUtcMs, bool estimated)
  {
    periodStartUtcMs_ = startUtcMs;
    estimatedTiming_ = estimated;
  }

  void setFrames (int frames)
  {
    data_->params.kin = frames;
    source_->frames = frames;
  }

  void reset (double period)
  {
    source_->epoch = receiveAudioEpochCounter ().fetch_add (1) + 1;
    capturedEnd_ = 0;
    localPeriodStartUtcMs_ = 0;
    periodStartUtcMs_ = 0;
    estimatedTiming_ = false;
    auto const capacity = sizeof data_->d2 / sizeof data_->d2[0];
    auto const periodFrames = static_cast<std::size_t> (
      std::ceil (period * RX_SAMPLE_RATE));
    std::fill_n (data_->d2, std::min (capacity, periodFrames), qint16 {0});
    setFrames (0);
  }

  ReceiveAudio capture (int end, double period, bool initialSilence = false)
  {
    static int const registered = qRegisterMetaType<ReceiveAudio> ("ReceiveAudio");
    (void) registered;
    auto block = std::make_shared<ReceiveAudioBlock> ();
    block->epoch = source_->epoch;
    block->start = capturedEnd_;
    block->periodFrames = std::min (NTMAX * RX_SAMPLE_RATE,
                                    int (period * RX_SAMPLE_RATE));
    block->periodStartUtcMs = periodStartUtcMs_;
    block->localPeriodStartUtcMs = localPeriodStartUtcMs_;
    block->estimatedTiming = estimatedTiming_;
    if (initialSilence)
      {
        Q_ASSERT (!capturedEnd_ && end > 0);
        block->silentPrefix = end;
      }
    else
      block->samples.assign (data_->d2 + capturedEnd_, data_->d2 + end);
    block->source = source_;
    capturedEnd_ = end;
    return block;
  }

private:
  std::unique_ptr<dec_data_t> data_;
  std::shared_ptr<ReceiveAudioSourceState> source_;
  int capturedEnd_ = 0;
  qint64 localPeriodStartUtcMs_ = 0;
  qint64 periodStartUtcMs_ = 0;
  bool estimatedTiming_ = false;
};

// GUI-owned assembly. Reject obsolete periods (their timestamps and settings
// need no longer describe current operation), gaps and duplicate delivery.
// DSP may mutate the accepted buffer without affecting producer storage.
class ReceiveAudioConsumer
{
public:
  bool accept (ReceiveAudio const& block, dec_data_t& target)
  {
    {
      QMutexLocker lock {&dec_data_mutex ()};
      if (!block || !block->source || block->epoch != block->source->epoch
          || block->epoch <= invalidThrough_) return false;
    }
    if (block->silentPrefix)
      {
        if (block->silentPrefix < 0 || block->silentPrefix > block->periodFrames
            || block->start || !block->samples.empty () || block->epoch == epoch_) return false;
      }
    else if (block->samples.empty ()) return false;
    if (block->start < 0 || block->end () > NTMAX * RX_SAMPLE_RATE
        || block->periodFrames < 0 || block->periodFrames > NTMAX * RX_SAMPLE_RATE
        || block->periodStartUtcMs < 0)
      return false;
    if (block->epoch == epoch_
        && (block->periodStartUtcMs != periodStartUtcMs_
            || block->estimatedTiming != estimatedTiming_)) return false;
    if (block->epoch != epoch_)
      {
        if (block->epoch < epoch_ || block->start != 0) return false;
        auto const clearFrames = std::min (NTMAX * RX_SAMPLE_RATE,
          std::max ({periodFrames_, block->periodFrames, target.params.kin}));
        std::fill_n (target.d2, clearFrames, short {0});
        periodFrames_ = block->periodFrames;
        periodStartUtcMs_ = block->periodStartUtcMs;
        estimatedTiming_ = block->estimatedTiming;
        target.params.kin = 0;
        epoch_ = block->epoch;
      }
    if (block->start != target.params.kin) return false;
    std::copy (block->samples.begin (), block->samples.end (), target.d2 + block->start);
    target.params.kin = block->end ();
    return true;
  }
  void invalidate ()
  {
    QMutexLocker lock {&dec_data_mutex ()};
    invalidThrough_ = receiveAudioEpochCounter ().load ();
    epoch_ = 0;
    periodStartUtcMs_ = 0;
    estimatedTiming_ = false;
  }
  quint64 epoch () const { return epoch_; }
  qint64 periodStartUtcMs () const { return periodStartUtcMs_; }
  bool estimatedTiming () const { return estimatedTiming_; }
private:
  quint64 epoch_ = 0;
  quint64 invalidThrough_ = 0;
  int periodFrames_ = 0;
  qint64 periodStartUtcMs_ = 0;
  bool estimatedTiming_ = false;
};
#endif
