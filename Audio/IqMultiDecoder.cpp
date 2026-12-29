#include "IqMultiDecoder.hpp"

#include "IqDecodeText.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QProcess>
#include <QStringList>
#include <QTimer>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

struct IqMultiDecoder::Job
{
  IqMultiChannelRx::Period period;
  std::vector<double> offsets;
  IqMultiDecoder::Params params;        // as they were when the period arrived
  quint64 serial {0};                   // tells this job's signals from an older one's
  QString utc;                          // HHmm, or HHmmss for periods under 60 s
  QDir dir;
  std::vector<std::unique_ptr<QProcess>> procs;
  int next {0};
  int running {0};
  int done {0};
  int failed {0};
  std::vector<IqChannelDecode> found;
};

IqMultiDecoder::IqMultiDecoder (QObject * parent)
  : QObject {parent}
  , dir_ {QDir::temp ().filePath (QString {"wsjtx_iq_channels_%1"}.arg (QCoreApplication::applicationPid ()))}
{
  qRegisterMetaType<QList<IqMultiDecoder::Decode>> ("QList<IqMultiDecoder::Decode>");
  // directories of runs that did not end cleanly (the slots' too: both carry the process id); on the
  // decoder's thread, as the temp folder can be large
  QMetaObject::invokeMethod (this, [] {
      IqDecodeText::removeStaleDirs (QDir::temp (), {"wsjtx_iq_channels_*", "wsjtx_iq_hunt_*"},
                                     24 * 3600, QDateTime::currentDateTime ());
    }, Qt::QueuedConnection);
}

IqMultiDecoder::~IqMultiDecoder ()
{
  job_.reset ();                         // kills any process still running
  waiting_.reset ();
  dir_.removeRecursively ();
}

bool IqMultiDecoder::parseLine (QString const& line, int * snr, double * dt, int * audio_hz,
                                QString * message, QString * utc, bool jt65, QString * flags)
{
  return IqDecodeText::parseLine (line, snr, dt, audio_hz, message, utc, jt65, flags);
}

bool IqMultiDecoder::jt65FlagsMarkNoise (QString const& flags)
{
  return IqDecodeText::jt65FlagsMarkNoise (flags);
}

bool IqMultiDecoder::plausible (QString const& message)
{
  return IqDecodeText::plausible (message);
}

void IqMultiDecoder::decode (IqMultiChannelRx::Period period, std::vector<double> offsets)
{
  if (offsets.empty ()) return;           // no channel: nothing would ever end the job
  auto job = std::make_unique<Job> ();
  job->period = std::move (period);
  job->offsets = std::move (offsets);
  job->params = params_;
  job->serial = ++serial_;
  job->utc = QDateTime::fromSecsSinceEpoch (static_cast<qint64> (job->period.start_utc_s)).toUTC ()
               .toString (params_.period_s >= 60.0 ? "HHmm" : "HHmmss");
  if (job_)
    {
      if (waiting_) Q_EMIT periodSkipped ();
      waiting_ = std::move (job);        // replaces an older waiting period
      return;
    }
  job_ = std::move (job);
  start_next ();
}

void IqMultiDecoder::cancel ()
{
  waiting_.reset ();
  if (!job_) return;
  for (auto& p : job_->procs)
    if (p && p->state () != QProcess::NotRunning) p->kill ();
  job_.reset ();                         // job_ is empty before the processes are destroyed
}

void IqMultiDecoder::start_next ()
{
  Job& j = *job_;
  if (j.next == 0)
    {
      j.procs.resize (j.offsets.size ());
      j.dir = dir_;
      dir_.mkpath (".");
    }
  Params const& params = j.params;
  while (j.running < params.maxParallel && j.next < static_cast<int> (j.offsets.size ()))
    {
      int const k = j.next++;
      QString const cdir = dir_.filePath (QString {"ch%1"}.arg (k));
      QDir {}.mkpath (cdir);
      // Each run has its own data directory (concurrent jt9 runs must not write one wisdom or timer
      // file) but starts from the FFT plans an earlier run of this mode saved, which it would
      // otherwise take about half a second to create again.
      QString const master = dir_.filePath (QString {"jt9_wisdom_%1.dat"}.arg (params.mode));
      if (QFile::exists (master)) QFile::copy (master, QDir {cdir}.filePath ("jt9_wisdom.dat"));
      // the JT65 deep search reads the known calls from the data directory, as in the main decoder
      if (params.mode == "JT65" && !params.call3_path.isEmpty ())
        QFile::copy (params.call3_path, QDir {cdir}.filePath ("CALL3.TXT"));
      QString const wav = QDir {cdir}.filePath (QString {"000101_%1.wav"}.arg (j.utc));
      IqDecodeText::writeWav12k (wav, j.period.audio[k]);
      j.period.audio[k].clear ();
      j.period.audio[k].shrink_to_fit ();
      auto proc = std::make_unique<QProcess> ();
      proc->setWorkingDirectory (cdir);
#ifdef Q_OS_WIN
      // below normal, as the slots' decoders are: many run at once (threads - 1, at most 12), and
      // the main decoder must not wait for them
      proc->setCreateProcessArgumentsModifier ([] (QProcess::CreateProcessArguments * a) {
          a->flags |= BELOW_NORMAL_PRIORITY_CLASS;
        });
#endif
      QStringList args;
      if (params.mode == "FT8")
        {
          args << "--ft8" << "-p" << QString::number (params.period_s) << "-d" << QString::number (params.depth)
               << "-L" << "200" << "-H" << "4900";
        }
      else
        {
          // JT65 with the deep search (bit 32 of the depth), which reads the known calls
          int const depth = params.mode == "JT65" ? params.depth | 32 : params.depth;
          args << (params.mode == "Q65" ? "--q65" : "--jt65") << "-b" << QString (params.submode)
               << "-p" << QString::number (params.period_s) << "-d" << QString::number (depth)
               << "-L" << "200" << "-H" << "4900" << "-f" << "2500" << "-F" << QString::number (params.ftol);
          // JT65 always with the VHF profile: without it jt9 prints no flags, so a low-quality
          // deep-search guess cannot be told from a decode
          if (params.vhf || params.mode == "JT65") args << "-X" << "64";
        }
      if (!params.share_dir.isEmpty ()) args << "-r" << params.share_dir;
      // JT65 only: its deep search also reads the own call (else jt9 assumes K1ABC)
      if (params.mode == "JT65" && !params.my_call.isEmpty ()) args << "-c" << params.my_call;
      args << "-a" << cdir << "-t" << cdir << wav;
      quint64 const serial = j.serial;
      connect (proc.get (), QOverload<int, QProcess::ExitStatus>::of (&QProcess::finished), this,
               [this, k, serial] {if (job_ && job_->serial == serial) channel_done (k);});
      // a jt9 that cannot start never finishes: it counts as an empty channel. Qt reports
      // this from inside start (), so the report is queued until the process is recorded.
      connect (proc.get (), &QProcess::errorOccurred, this,
               [this, k, serial] (QProcess::ProcessError error) {
                 if (error == QProcess::FailedToStart && job_ && job_->serial == serial) channel_done (k);
               }, Qt::QueuedConnection);
      // one that hangs is ended after twice the period, and at least a minute
      QProcess * const raw_proc = proc.get ();
      QTimer::singleShot (static_cast<int> (2000.0 * std::max (30.0, params.period_s)), raw_proc, [raw_proc] {
          if (raw_proc->state () != QProcess::NotRunning) raw_proc->kill ();
        });
      j.procs[k] = std::move (proc);
      ++j.running;
      raw_proc->start (params.jt9_path, args);
    }
}

void IqMultiDecoder::channel_done (int k)
{
  if (!job_) return;
  Job& j = *job_;
  QProcess& p = *j.procs[k];
  bool const ok = p.exitStatus () == QProcess::NormalExit && p.exitCode () == 0
    && p.error () != QProcess::FailedToStart;
  if (!ok) ++j.failed;
  QString const text = ok ? QString::fromLocal8Bit (p.readAllStandardOutput ()) : QString {};
  for (QString const& line : text.split ('\n'))
    {
      int snr, audio;
      double dt;
      QString message, utc, flags;
      bool const jt65 = j.params.mode == "JT65";
      if (!parseLine (line, &snr, &dt, &audio, &message, &utc, jt65, &flags)) continue;
      if (jt65 && jt65FlagsMarkNoise (flags)) continue;
      IqChannelDecode d;
      d.channel = k;
      d.rf_offset_hz = iqRfOffsetHz (j.offsets[k], audio);
      d.dt = dt;
      d.snr = snr;
      d.message = message.toStdString ();
      j.found.push_back (std::move (d));
    }
  {
    // the first run of a mode that saved its plans provides them to the later ones; the file is
    // renamed into place, so no run ever reads a half-written one
    QString const cdir = QDir {j.dir}.filePath (QString {"ch%1"}.arg (k));
    QString const saved = QDir {cdir}.filePath ("jt9_wisdom.dat");
    QString const master = j.dir.filePath (QString {"jt9_wisdom_%1.dat"}.arg (j.params.mode));
    if (!QFile::exists (master) && QFile::exists (saved))
      {
        QString const part = master + ".part";
        QFile::remove (part);
        if (QFile::copy (saved, part) && !QFile::rename (part, master)) QFile::remove (part);
      }
    QDir {cdir}.removeRecursively ();
  }
  --j.running;
  ++j.done;
  if (j.done < static_cast<int> (j.offsets.size ()))
    {
      start_next ();
      return;
    }

  auto const merged = mergeChannelDecodes (j.found);
  QList<Decode> out;
  for (auto const& m : merged)
    {
      Decode d;
      d.offset_hz = m.rf_offset_hz;
      d.dt = m.dt;
      d.snr = m.snr;
      d.message = QString::fromStdString (m.message);
      d.utc = j.utc;
      d.channel = m.channel;
      d.mode = j.params.mode;
      out.push_back (d);
    }
  qint64 const start = static_cast<qint64> (j.period.start_utc_s);
  // the signals run while the job is torn down, so start a waiting period first
  std::unique_ptr<Job> finished_job = std::move (job_);
  if (waiting_)
    {
      job_ = std::move (waiting_);
      QMetaObject::invokeMethod (this, [this] {if (job_) start_next ();}, Qt::QueuedConnection);
    }
  Q_EMIT decoded (out, start);
  if (finished_job->failed) Q_EMIT decodersFailed (finished_job->failed, static_cast<int> (finished_job->offsets.size ()));
  // finished_job (and the QProcess that is still inside its finished signal) is
  // released on the next event loop turn
  Job * raw = finished_job.release ();
  QMetaObject::invokeMethod (this, [raw] {delete raw;}, Qt::QueuedConnection);
}
