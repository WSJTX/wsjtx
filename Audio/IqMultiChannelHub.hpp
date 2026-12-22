// -*- Mode: C++ -*-
#ifndef IQ_MULTI_CHANNEL_HUB_HPP__
#define IQ_MULTI_CHANNEL_HUB_HPP__

#include <atomic>
#include <complex>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "Audio/IqMultiChannelRx.hpp"
#include "Audio/IqStreamRate.hpp"

// Where the application asks for the extra decoding channels of the radio's IQ
// stream and gets their audio periods back.
//
// There is one IQ stream (one rig), so there is one hub. The stream's reader
// thread calls feed () with every read; the work of filtering the channels runs
// on the hub's own thread, so a slow machine cannot stall the stream reader.
// When the hub falls more than about ten seconds behind it drops what is
// queued and starts the channels afresh (the periods under way are lost).
class IqMultiChannelHub
{
public:
  using PeriodSink = std::function<void (IqMultiChannelRx::Period, std::vector<double> frequencies)>;

  static IqMultiChannelHub& instance ();

  // Any thread. The channels are given by the radio frequency of their audio 0 Hz, so the
  // dial does not matter to them. An empty list turns the channels off.
  void setPlan (std::vector<double> frequencies_hz, double period_s, PeriodSink sink);

  // The same for one of max_groups independent channel groups (each with its own period length
  // and sink), cut from the same IQ stream. setPlan is group 0 (Wide decode); the others serve
  // the other-mode slots. Changing one group leaves the others running.
  static constexpr int max_groups = 4;
  // Turning a group off (no sink) does not return while a sink is still running on the hub's
  // thread, so afterwards that group's sink is not called. Other groups keep running.
  void setGroupPlan (int group, std::vector<double> frequencies_hz, double period_s, PeriodSink sink);

  // The stream reader calls this when a new stream starts (its sample numbers begin again) with
  // the stream's rate: what is queued is dropped and the channels start afresh at that rate.
  void restart (int rate_hz = IqStreamRate::default_hz);

  // Any thread. The attenuation (negative) or gain of every channel of every group, on top of the fixed
  // level they are set to; the stream reader sets it from the receiver's own setting.
  void setGainDb (double db) {gain_db_.store (db);}

  // The stream reader. Cheap when off.
  void feed (std::complex<float> const * iq, std::size_t count, IqReceivePipeline::Read const&);

  ~IqMultiChannelHub ();

private:
  IqMultiChannelHub () = default;
  void run ();

  struct Item
  {
    std::vector<std::complex<float>> iq;
    IqReceivePipeline::Read read;
    int rate_hz {IqStreamRate::default_hz};   // the stream rate the samples were taken at
  };

  std::atomic<double> gain_db_ {0.0};
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable idle_;
  bool in_sink_ {false};
  bool release_rx_ {false};         // a plan was emptied: the hub thread frees that group's channel buffers
  std::thread thread_;
  bool stop_ {false};
  struct Group
  {
    std::vector<double> offsets;
    double period_s {60.0};
    PeriodSink sink;
    unsigned version {0};           // bumped on a plan change or a stream restart
  };
  Group groups_[max_groups];
  bool anyOffsets () const;
  std::deque<Item> queue_;
  std::size_t queued_samples_ {0};
  int rate_hz_ {IqStreamRate::default_hz};
};

#endif
