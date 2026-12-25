// -*- Mode: C++ -*-
#ifndef IQ_HUNT_SCHEDULER_HPP__
#define IQ_HUNT_SCHEDULER_HPP__

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include <QDir>
#include <QList>
#include <QObject>
#include <QString>

#include "Audio/IqHuntQueue.hpp"
#include "Audio/IqHuntRun.hpp"

class QProcess;
class QTimer;

// Runs the secondary-mode decodes: one jt9 (or wsprd) process per audio period,
// earliest deadline first, at most maxParallel at once (at below-normal
// priority on Windows). A period still waiting when its deadline
// (period end plus the lateness budget) passes is dropped and counted.
class IqHuntScheduler : public QObject
{
  Q_OBJECT

public:
  struct Params
  {
    QString jt9_path;
    QString wsprd_path;
    QString my_call;                // given to jt9 when not empty (otherwise it assumes K1ABC)
    QString share_dir;              // as jt9 -r
    QString call3_path;             // CALL3.TXT for the JT65 deep search (empty: none)
    int maxParallel {2};
    double budget_s {45.0};
  };

  struct Result
  {
    int slot {0};
    IqHuntRun::Mode mode {IqHuntRun::Mode::FT8};
    IqHuntRun::Slot what;           // the slot's setting when the job was submitted
    double table_hz {0.0};          // the slot's working frequency then
    QString utc;                    // HHMM or HHMMSS of the period
    int snr {0};
    double dt {0.0};
    double frequency_hz {0.0};      // radio frequency of the signal
    QString message;                // WSPR: "call grid power"
    QString call, grid;             // WSPR only
    int power_dbm {0};              // WSPR only
  };

  // The decode line of a (non-WSPR) result in jt9's column layout, which DecodedText reads by
  // position; the audio column is relative to the slot's working frequency.
  static QString decodeLine (Result const& x);

  explicit IqHuntScheduler (QObject * parent = nullptr);
  ~IqHuntScheduler () override;

  void setParams (Params const& p);
  // The current UTC in seconds; replaceable so tests need no real clock.
  void setClock (std::function<double ()> clock) {clock_ = std::move (clock);}
  // Where the job directories go (default: a folder in the temp directory).
  void setWorkDir (QString const& dir) {root_ = QDir {dir};}

  // audio: one 12 kHz period; dial_hz: the radio frequency of its audio 0 Hz.
  // table_hz: the slot's working frequency, reported back with every result.
  void submit (int slot, IqHuntRun::Slot const& what, double period_start_utc,
               std::vector<short> audio, double dial_hz, double table_hz = 0.0);

  // Drops everything waiting and ends what runs; nothing is reported for it.
  void cancel ();

  // The same for one slot: its waiting periods are removed and its running ones ended, nothing
  // is reported for them (its setting changed, so they belong to what is no longer shown).
  void cancelSlot (int slot);

  // Sets the dropped and failed counts of all slots back to zero. Waiting and running periods are not touched.
  void resetDropped ();

  // Readable from another thread: the count as it was after the last queue change.
  int dropped (int slot) const
  {
    return slot >= 0 && slot < max_slots ? dropped_[slot].load () : 0;
  }
  int droppedTotal () const {return queue_.droppedTotal ();}
  // Periods whose decoder could not start, crashed, was ended for taking too long or reported an
  // error, readable from another thread. A cancelled one is not a failure.
  int failed (int slot) const
  {
    return slot >= 0 && slot < max_slots ? failed_[slot].load () : 0;
  }
  int running () const {return static_cast<int> (running_.size ());}
  int pending () const {return static_cast<int> (queue_.pending ());}

Q_SIGNALS:
  void decoded (QList<IqHuntScheduler::Result> results, qint64 period_start_utc_s);

private:
  struct Waiting
  {
    IqHuntRun::Slot what;
    int slot {0};
    double start {0.0};
    double dial_hz {0.0};
    double table_hz {0.0};
    std::vector<short> audio;
  };
  struct Running;

  void publishDropped ();
  // Removes what an overlapping channel of the same slot and period already reported.
  void dropRepeats (qint64 start, QList<Result>& results);
  void pump ();
  void start (std::uint64_t id, Waiting w);
  void finished (std::uint64_t id);
  double now () const;

  Params params_;
  QDir root_;
  std::function<double ()> clock_;
  IqHuntQueue queue_;
  std::map<std::uint64_t, Waiting> waiting_;
  std::map<std::uint64_t, std::unique_ptr<Running>> running_;
  std::uint64_t next_id_ {1};
  struct Reported
  {
    int slot;
    qint64 start;
    double frequency_hz;
    QString message;
  };
  std::vector<Reported> reported_;       // recent periods only
  QTimer * timer_ {nullptr};
  static constexpr int max_slots {8};
  std::atomic<int> dropped_[max_slots] {};
  std::atomic<int> failed_[max_slots] {};
};

Q_DECLARE_METATYPE (IqHuntScheduler::Result)

#endif
