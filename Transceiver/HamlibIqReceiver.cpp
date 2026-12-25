#include "HamlibIqReceiver.hpp"

#include <chrono>
#include <cmath>
#include <complex>
#include <string>
#include <utility>

#include "Audio/IqMultiChannelHub.hpp"
#include "Audio/IqReceivePipeline.hpp"
#include "Audio/IqReceiveWriter.hpp"
#include "DecDataMutex.hpp"
#include "wsjtx_config.h"

#if HAVE_HAMLIB_IQ_API
#include <hamlib/rig.h>
#endif

HamlibIqReceiver::HamlibIqReceiver (BlockSink blocks, EventSink events)
  : blocks_ {std::move (blocks)}
  , events_ {std::move (events)}
{
}

HamlibIqReceiver::~HamlibIqReceiver ()
{
  stop ();
}

bool HamlibIqReceiver::supported ()
{
#if HAVE_HAMLIB_IQ_API
  return true;
#else
  return false;
#endif
}

HamlibIqReceiver::Status HamlibIqReceiver::status () const
{
  Status s;
  s.running = running_;
  s.in_range = in_range_;
  s.time_ok = time_ok_;
  s.lost_samples = lost_;
  s.centre_hz = centre_hz_;
  return s;
}

#if HAVE_HAMLIB_IQ_API

namespace
{
  // the error alone: rigerror () adds Hamlib's debug history
  std::string error_text (int rc)
  {
    std::string text {rigerror2 (rc)};
    while (!text.empty () && ('\n' == text.back () || '\r' == text.back ())) text.pop_back ();
    return text;
  }
}

bool HamlibIqReceiver::start (void * rig, int sample_rate_hz, std::string * error)
{
  stop ();
  RIG * r = static_cast<RIG *> (rig);
  rig_stream_config * cfg = rig_stream_config_alloc ();
  if (!cfg)
    {
      if (error) *error = "out of memory";
      return false;
    }
  cfg->type = RIG_STREAM_TYPE_IQ_RX;
  cfg->format = RIG_STREAM_FORMAT_IQ_CF32;
  cfg->sample_rate = static_cast<unsigned> (sample_rate_hz);
  cfg->channels = 1;
  cfg->buffer_duration_ms = 8000;
  rig_stream_t * stream = nullptr;
  int const rc = rig_stream_open (r, cfg, &stream);
  rig_stream_config_free (cfg);
  if (rc != RIG_OK || !stream)
    {
      if (error) *error = "cannot open the IQ stream: " + error_text (rc);
      return false;
    }
  rig_ = rig;
  stream_ = stream;
  rate_ = sample_rate_hz;
  stop_ = false;
  lost_ = 0;
  in_range_ = true;
  time_ok_ = false;
  restart_ = true;
  running_ = true;
  thread_ = std::thread {[this] {run ();}};
  return true;
}

void HamlibIqReceiver::stop ()
{
  if (!running_ && !thread_.joinable ()) return;
  stop_ = true;
  if (thread_.joinable ()) thread_.join ();
  if (stream_)
    {
      rig_stream_close (static_cast<RIG *> (rig_), static_cast<rig_stream_t *> (stream_));
      stream_ = nullptr;
    }
  running_ = false;
}

void HamlibIqReceiver::run ()
{
  using clock = std::chrono::steady_clock;
  auto const repeat = std::chrono::seconds {30};

  RIG * rig = static_cast<RIG *> (rig_);
  rig_stream_t * stream = static_cast<rig_stream_t *> (stream_);
  IqReceivePipeline pipeline {rate_};
  IqReceiveWriter writer;
  IqMultiChannelHub::instance ().restart (rate_);       // a new stream numbers its samples afresh
  // 5.9 Hz bins (FT8/FT4), 2.9 Hz (JT65/Q65, as QMAP), 0.49 Hz (weak carriers) at every rate
  IqSpectrum overview {rate_, IqStreamRate::fftSizeFor (rate_, 16384), 2},
    medium {rate_, IqStreamRate::fftSizeFor (rate_, 32768), 1},
    fine {rate_, IqStreamRate::fftSizeFor (rate_, 196608), 1};
  std::uint64_t lost_seen = 0, lost_told = 0;
  clock::time_point lost_when;
  std::vector<std::complex<float>> buf (16384);
  unsigned long reads = 0;
  bool range_active = false, time_active = false, out_of_range = false;
  clock::time_point range_told, time_told, out_since;
  bool no_data = false;
  clock::time_point no_data_told, last_data = clock::now ();
  // The stream arrives late, so our signal is still in it for a while after the key is up.
  auto const own_tx_tail = std::chrono::seconds {2};
  clock::time_point last_keyed = clock::now () - own_tx_tail;

  // Report a condition when it begins and every 30 s while it lasts.
  auto announce = [&] (bool condition, bool& active, clock::time_point& told, Event event) {
    auto const now = clock::now ();
    if (!condition)
      {
        active = false;
      }
    else if (!active || now - told >= repeat)
      {
        active = true;
        told = now;
        if (events_) events_ (event, {});
      }
  };

  while (!stop_)
    {
      size_t got = 0;
      rig_stream_read_info info {};
      int const rc = rig_stream_read (rig, stream, buf.data (), buf.size () * sizeof buf[0],
                                      &got, 500, &info);
      if (rc == -RIG_ETIMEOUT || (rc == RIG_OK && !got))
        {
          // The radio's data can stop while its control connection stays up.
          auto const now = clock::now ();
          if (keyed_) last_data = now;
          double const silent_s = std::chrono::duration<double> (now - last_data).count ();
          if (silent_s >= no_data_limit_s_ && (!no_data || now - no_data_told >= repeat))
            {
              no_data = true;
              no_data_told = now;
              if (events_) events_ (Event::NoData, std::to_string (std::lround (silent_s)) + " s");
            }
          continue;
        }
      if (rc != RIG_OK)
        {
          if (!stop_ && events_) events_ (Event::StreamStopped, error_text (rc));
          break;
        }
      last_data = clock::now ();
      if (keyed_) last_keyed = last_data;
      if (no_data)
        {
          no_data = false;
          if (events_) events_ (Event::DataResumed, {});
        }
      ++reads;

      rig_stream_metadata meta {};
      double centre = centre_hz_;
      if (rig_stream_read_metadata (rig, stream, &meta) == RIG_OK
          && (meta.field_mask & RIG_STREAM_META_CENTER_FREQ))
        {
          centre = meta.center_freq;
        }
      if (centre <= 0.0) continue;             // nothing can be placed yet
      centre_hz_ = centre;

      // Host, GPS, NTP and PTP stamps are UTC. A radio's own epoch is not, but the FlexRadio backend
      // labels its stamps RADIO when the radio has a TCXO (a FLEX-8600 does) and takes them from the
      // host clock; it is the only backend that offers this stream today, and one whose RADIO stamps
      // are a real epoch must not be added without revisiting this test. Without RADIO the time base
      // would come from the first reads, which carry a HOST label, and never be corrected.
      bool const utc = info.time_valid
        && (info.time_source == RIG_STREAM_TIME_SRC_HOST
            || info.time_source == RIG_STREAM_TIME_SRC_GPS
            || info.time_source == RIG_STREAM_TIME_SRC_NTP
            || info.time_source == RIG_STREAM_TIME_SRC_PTP
            || info.time_source == RIG_STREAM_TIME_SRC_RADIO);

      writer.setPeriod (period_s_);
      writer.setBlockFrames (block_frames_);
      writer.setGainDb (gain_db_);
      IqMultiChannelHub::instance ().setGainDb (gain_db_);
      if (restart_.exchange (false)) writer.reset ();
      pipeline.setDialHz (dial_hz_);

      IqReceivePipeline::Read read;
      read.sample_index = info.sample_index;
      read.time_valid = utc;
      read.host_utc_s = static_cast<double> (info.seconds) + info.picoseconds * 1e-12;
      read.centre_hz = centre;
      read.own_tx = last_data - last_keyed < own_tx_tail;
      pipeline.push (buf.data (), got / sizeof buf[0], read);
      // The channels of the multi-channel decoder use this pipeline's time base: the
      // stream stamps only some reads, and a stamp it missed would leave them without time.
      IqReceivePipeline::Read shared = read;
      shared.time_valid = pipeline.anchorValid ();
      if (shared.time_valid) shared.host_utc_s = pipeline.utcOfSampleIndex (info.sample_index);
      IqMultiChannelHub::instance ().feed (buf.data (), got / sizeof buf[0], shared);

      in_range_ = pipeline.inRange ();
      time_ok_ = pipeline.anchorValid ();
      lost_ = pipeline.lostInputSamples ();
      // a hole the stream counted: said once, with its length, and not more often than every 2 s
      if (lost_ > lost_told && events_ && clock::now () - lost_when >= std::chrono::seconds {2})
        {
          lost_when = clock::now ();
          events_ (Event::SamplesLost,
                   std::to_string (static_cast<long long> (std::ceil (1000.0 * static_cast<double> (lost_ - lost_told) / rate_))) + " ms");
          lost_told = lost_;
        }
      if (spectrum_)
        {
          if (pipeline.lostInputSamples () != lost_seen)
            {
              lost_seen = pipeline.lostInputSamples ();
              overview.gap ();
              medium.gap ();
              fine.gap ();
            }
          for (IqSpectrum * s : {&overview, &medium, &fine})
            {
              s->push (buf.data (), got / sizeof buf[0]);
              for (auto& row : s->takeRows ())
                {
                  row.centre_hz = centre;
                  spectrum_ (std::move (row));
                }
            }
        }
      // The transceiver retunes the radio when it starts out of range, so only
      // a condition that outlasts those attempts is worth reporting.
      if (pipeline.inRange ())
        {
          out_of_range = false;
        }
      else if (!out_of_range)
        {
          out_of_range = true;
          out_since = clock::now ();
        }
      announce (out_of_range && clock::now () - out_since >= std::chrono::seconds {20},
                range_active, range_told, Event::OutOfRange);
      // a few unstamped reads are normal; many with no anchor are not
      announce (reads > 400 && !pipeline.anchorValid (), time_active, time_told, Event::NoUtcTime);

      writer.setLevelHeld (read.own_tx);
      // The blocks share their source state with the decoder side, which reads it under the mutex.
      auto blocks = writer.process (pipeline, dec_data_mutex ());
      if (!blocks.empty () && blocks_) blocks_ (std::move (blocks));
    }
  running_ = false;
}

#else

bool HamlibIqReceiver::start (void *, int, std::string * error)
{
  if (error) *error = "this build of Hamlib has no stream support";
  return false;
}

void HamlibIqReceiver::stop () {running_ = false;}
void HamlibIqReceiver::run () {}

#endif
