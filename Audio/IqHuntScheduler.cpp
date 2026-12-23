#include "IqHuntScheduler.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QProcess>
#include <QTextStream>
#include <QTimer>

#include <algorithm>
#include <cmath>

#include "Audio/IqDecodeText.hpp"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using IqHuntRun::Mode;

struct IqHuntScheduler::Running
{
  Waiting w;
  QString dir;
  std::unique_ptr<QProcess> proc;
};

namespace
{
  QStringList toList (std::vector<std::string> const& a)
  {
    QStringList l;
    for (auto const& s : a) l << QString::fromStdString (s);
    return l;
  }
}

QString IqHuntScheduler::decodeLine (Result const& x)
{
  char const * marker = ":";
  switch (x.mode)
    {
    case IqHuntRun::Mode::FT8: marker = "~"; break;
    case IqHuntRun::Mode::FT4: marker = "+"; break;
    case IqHuntRun::Mode::JT65: marker = "#"; break;
    default: break;
    }
  int const audio = std::max (0, std::min (9999, static_cast<int> (std::lround (x.frequency_hz - x.table_hz))));
  return QString {"%1%2%3%4 %5  %6"}.arg (x.utc).arg (x.snr, 4).arg (x.dt, 5, 'f', 1).arg (audio, 5).arg (marker).arg (x.message);
}

IqHuntScheduler::IqHuntScheduler (QObject * parent)
  : QObject {parent}
  , root_ {QDir::temp ().filePath (QString {"wsjtx_iq_hunt_%1"}.arg (QCoreApplication::applicationPid ()))}
  , clock_ {[] {return static_cast<double> (QDateTime::currentMSecsSinceEpoch ()) / 1000.0;}}
  , timer_ {new QTimer {this}}
{
  qRegisterMetaType<QList<IqHuntScheduler::Result>> ("QList<IqHuntScheduler::Result>");
  // a period waiting behind busy processes still expires when nothing finishes
  timer_->setInterval (1000);
  connect (timer_, &QTimer::timeout, this, &IqHuntScheduler::pump);
}

IqHuntScheduler::~IqHuntScheduler ()
{
  cancel ();
  root_.removeRecursively ();
}

double IqHuntScheduler::now () const {return clock_ ();}

void IqHuntScheduler::setParams (Params const& p)
{
  params_ = p;
  queue_.setBudget (p.budget_s);
}

void IqHuntScheduler::submit (int slot, IqHuntRun::Slot const& what, double period_start_utc,
                              std::vector<short> audio, double dial_hz, double table_hz)
{
  Waiting w;
  w.what = what;
  w.slot = slot;
  w.start = period_start_utc;
  w.dial_hz = dial_hz;
  w.table_hz = table_hz;
  w.audio = std::move (audio);
  std::uint64_t const id = next_id_++;
  queue_.add ({slot, period_start_utc, IqHuntRun::periodSeconds (what), id});
  waiting_.emplace (id, std::move (w));
  if (!timer_->isActive ()) timer_->start ();
  pump ();
}

// A signal in the overlap of two channels is decoded by both, in separate jobs. The first copy
// reported stays; a later one with the same message (JT65's " OOO" mark ignored) within 10 Hz is
// dropped. Unlike the merge of Wide decode this keeps the first copy, not the one with the best SNR,
// and a " OOO" mark on a later copy is lost.
void IqHuntScheduler::dropRepeats (qint64 start, QList<Result>& results)
{
  reported_.erase (std::remove_if (reported_.begin (), reported_.end (),
                                   [start] (Reported const& r) {return r.start < start - 900;}), reported_.end ());
  auto const key = [] (QString const& m) {
    QString k = m.simplified ();
    if (k.endsWith (" OOO")) k.chop (4);
    return k;
  };
  QList<Result> kept;
  for (auto const& x : results)
    {
      QString const k = key (x.message);
      bool repeat = false;
      for (auto const& r : reported_)
        if (r.slot == x.slot && r.start == start && r.message == k
            && std::fabs (r.frequency_hz - x.frequency_hz) < 10.0)
          {
            repeat = true;
            break;
          }
      if (repeat) continue;
      reported_.push_back ({x.slot, start, x.frequency_hz, k});
      kept << x;
    }
  results = kept;
}

void IqHuntScheduler::cancel ()
{
  // A process ending while it is destroyed would call finished () on the map being cleared:
  // the map is emptied first and the processes are cut loose from this object before they end.
  auto doomed = std::move (running_);
  running_.clear ();
  QStringList dirs;
  for (auto& kv : doomed)
    {
      dirs << kv.second->dir;
      if (kv.second->proc)
        {
          QObject::disconnect (kv.second->proc.get (), nullptr, this, nullptr);
          if (kv.second->proc->state () != QProcess::NotRunning) kv.second->proc->kill ();
        }
    }
  doomed.clear ();
  for (auto const& d : dirs) QDir {d}.removeRecursively ();
  waiting_.clear ();
  reported_.clear ();
  queue_ = IqHuntQueue {};
  queue_.setBudget (params_.budget_s);
  for (auto& f : failed_) f = 0;
  timer_->stop ();
  publishDropped ();
}

void IqHuntScheduler::cancelSlot (int slot)
{
  std::vector<std::uint64_t> removed;
  queue_.removeSlot (slot, &removed);
  for (auto id : removed) waiting_.erase (id);
  reported_.erase (std::remove_if (reported_.begin (), reported_.end (),
                                   [slot] (Reported const& r) {return r.slot == slot;}), reported_.end ());
  std::vector<std::unique_ptr<Running>> doomed;
  for (auto it = running_.begin (); it != running_.end ();)
    {
      if (it->second->w.slot == slot)
        {
          doomed.push_back (std::move (it->second));
          it = running_.erase (it);
        }
      else
        {
          ++it;
        }
    }
  for (auto& r : doomed)
    {
      if (r->proc)
        {
          QObject::disconnect (r->proc.get (), nullptr, this, nullptr);
          if (r->proc->state () != QProcess::NotRunning) r->proc->kill ();
        }
      QDir {r->dir}.removeRecursively ();
    }
  pump ();
}

void IqHuntScheduler::resetDropped ()
{
  queue_.resetDropped ();
  for (auto& f : failed_) f = 0;
  publishDropped ();
}

void IqHuntScheduler::publishDropped ()
{
  for (int s = 0; s < max_slots; ++s) dropped_[s].store (queue_.dropped (s));
}

void IqHuntScheduler::pump ()
{
  struct Publish {IqHuntScheduler * t; ~Publish () {t->publishDropped ();}} publish {this};
  {
    // periods waiting behind busy processes expire too
    std::vector<std::uint64_t> expired;
    queue_.expire (now (), &expired);
    for (auto id : expired) waiting_.erase (id);
  }
  while (static_cast<int> (running_.size ()) < std::max (1, params_.maxParallel))
    {
      std::vector<std::uint64_t> dropped;
      auto job = queue_.take (now (), &dropped);
      for (auto id : dropped) waiting_.erase (id);
      if (!job) break;
      auto it = waiting_.find (job->payload);
      if (it == waiting_.end ()) continue;
      Waiting w = std::move (it->second);
      waiting_.erase (it);
      start (job->payload, std::move (w));
    }
  if (running_.empty () && waiting_.empty ()) timer_->stop ();
}

void IqHuntScheduler::start (std::uint64_t id, Waiting w)
{
  auto r = std::make_unique<Running> ();
  r->dir = root_.filePath (QString {"job%1"}.arg (id));
  QDir {}.mkpath (r->dir);
  bool const wspr = w.what.mode == Mode::WSPR;
  double const period = IqHuntRun::periodSeconds (w.what);
  QDateTime const t = QDateTime::fromSecsSinceEpoch (static_cast<qint64> (w.start)).toUTC ();
  QString const name = wspr ? t.toString ("yyMMdd_HHmm") + ".wav"
                            : QString {"000101_%1.wav"}.arg (t.toString (period >= 60.0 ? "HHmm" : "HHmmss"));
  QString const wav = QDir {r->dir}.filePath (name);
  IqDecodeText::writeWav12k (wav, w.audio);
  w.audio.clear ();
  w.audio.shrink_to_fit ();
  if (w.what.mode == Mode::JT65 && !params_.call3_path.isEmpty ())
    QFile::copy (params_.call3_path, QDir {r->dir}.filePath ("CALL3.TXT"));
  QStringList args;
  QString program;
  if (wspr)
    {
      program = params_.wsprd_path;
      args = toList (IqHuntRun::wsprdArgs (r->dir.toStdString (), wav.toStdString (), w.dial_hz / 1e6));
    }
  else
    {
      program = params_.jt9_path;
      args = toList (IqHuntRun::jt9Args (w.what, r->dir.toStdString (), wav.toStdString (),
                                         params_.my_call.toStdString ()));
      // the wav is the last argument; -r goes before it
      if (!params_.share_dir.isEmpty ())
        {
          args.insert (args.size () - 1, params_.share_dir);
          args.insert (args.size () - 2, QStringLiteral ("-r"));
        }
    }
  r->proc = std::make_unique<QProcess> ();
  r->proc->setWorkingDirectory (r->dir);
#ifdef Q_OS_WIN
  r->proc->setCreateProcessArgumentsModifier ([] (QProcess::CreateProcessArguments * a) {
      a->flags |= BELOW_NORMAL_PRIORITY_CLASS;
    });
#endif
  QProcess * const raw = r->proc.get ();
  r->w = std::move (w);
  running_.emplace (id, std::move (r));
  connect (raw, QOverload<int, QProcess::ExitStatus>::of (&QProcess::finished), this,
           [this, id] {finished (id);});
  // a program that cannot start never finishes: counted as failed. Qt reports this from inside
  // start (), so the report is queued until the process is recorded.
  connect (raw, &QProcess::errorOccurred, this, [this, id] (QProcess::ProcessError e) {
      if (e == QProcess::FailedToStart) finished (id);
    }, Qt::QueuedConnection);
  // one that hangs is ended after twice its period, and at least a minute
  QTimer::singleShot (static_cast<int> (2000.0 * std::max (30.0, period)), raw, [raw] {
      if (raw->state () != QProcess::NotRunning) raw->kill ();
    });
  raw->start (program, args);
}

void IqHuntScheduler::finished (std::uint64_t id)
{
  auto it = running_.find (id);
  if (it == running_.end ()) return;
  std::unique_ptr<Running> r = std::move (it->second);
  running_.erase (it);
  QList<Result> results;
  bool const ok = r->proc->exitStatus () == QProcess::NormalExit
                  && r->proc->exitCode () == 0
                  && r->proc->error () != QProcess::FailedToStart;
  Waiting const& w = r->w;
  if (!ok && w.slot >= 0 && w.slot < max_slots) ++failed_[w.slot];
  if (ok && w.what.mode == Mode::WSPR)
    {
      QFile f {QDir {r->dir}.filePath ("ALL_WSPR.TXT")};
      if (f.open (QIODevice::ReadOnly | QIODevice::Text))
        {
          QTextStream in {&f};
          while (!in.atEnd ())
            {
              auto s = IqHuntRun::parseWsprLine (in.readLine ().toStdString ());
              if (!s) continue;
              if (s->call.find ("...") != std::string::npos) continue;   // a hash wsprd cannot resolve here
              Result x;
              x.slot = w.slot;
              x.mode = w.what.mode;
              x.what = w.what;
              x.table_hz = w.table_hz;
              x.utc = QString::fromStdString (s->utc);
              x.snr = s->snr;
              x.dt = s->dt;
              x.frequency_hz = s->freq_mhz * 1e6;
              x.call = QString::fromStdString (s->call);
              x.grid = QString::fromStdString (s->grid);
              x.power_dbm = s->power_dbm;
              x.message = (x.call + ' ' + x.grid + ' ' + QString::number (x.power_dbm)).simplified ();
              results << x;
            }
        }
    }
  else if (ok)
    {
      bool const jt65 = w.what.mode == Mode::JT65;
      QString const text = QString::fromLocal8Bit (r->proc->readAllStandardOutput ());
      for (QString const& line : text.split ('\n'))
        {
          int snr, audio;
          double dt;
          QString message, utc, flags;
          if (!IqDecodeText::parseLine (line, &snr, &dt, &audio, &message, &utc, jt65, &flags)) continue;
          if (!IqDecodeText::plausible (message, true)) continue;
          if (jt65 && IqDecodeText::jt65FlagsMarkNoise (flags)) continue;
          Result x;
          x.slot = w.slot;
          x.mode = w.what.mode;
          x.what = w.what;
          x.table_hz = w.table_hz;
          x.utc = utc;
          x.snr = snr;
          x.dt = dt;
          x.frequency_hz = w.dial_hz + audio;
          x.message = message;
          results << x;
        }
    }
  qint64 const start = static_cast<qint64> (w.start);
  QString const dir = r->dir;
  // This runs inside the process's own finished () or errorOccurred () signal, so the object must
  // not be deleted here: it is freed once control is back in the event loop.
  if (r->proc) r->proc.release ()->deleteLater ();
  r.reset ();
  QDir {dir}.removeRecursively ();
  dropRepeats (start, results);
  if (!results.isEmpty ()) Q_EMIT decoded (results, start);
  pump ();
}
