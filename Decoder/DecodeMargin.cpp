#include "DecodeMargin.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <random>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTime>
#include <QTemporaryDir>
#include <QTimer>
#include <QtEndian>

#include "moc_DecodeMargin.cpp"

namespace DecodeMargin
{
  namespace
  {
    double const pi = std::acos (-1.);

    // the short runs that find where to start
    constexpr int probe_trials = 2;
    constexpr double probe_step = 3.;

    double uniform (std::mt19937_64& generator)
    {
      // (0,1], identical on every platform unlike std::uniform_real_distribution
      return ((generator () >> 11) + 1) * (1. / 9007199254740992.);
    }

    void fft (std::vector<std::complex<double>>& x)
    {
      auto const n = x.size ();
      for (size_t i = 1, j = 0; i < n; ++i)
        {
          auto bit = n >> 1;
          for (; j & bit; bit >>= 1) j ^= bit;
          j ^= bit;
          if (i < j) std::swap (x[i], x[j]);
        }
      for (size_t length = 2; length <= n; length <<= 1)
        {
          auto const w = std::polar (1., -2. * pi / length);
          for (size_t i = 0; i < n; i += length)
            {
              std::complex<double> u {1., 0.};
              for (size_t k = 0; k < length / 2; ++k, u *= w)
                {
                  auto const a = x[i + k];
                  auto const b = x[i + k + length / 2] * u;
                  x[i + k] = a + b;
                  x[i + k + length / 2] = a - b;
                }
            }
        }
    }

    double median (std::vector<double> v)
    {
      auto const mid = v.begin () + v.size () / 2;
      std::nth_element (v.begin (), mid, v.end ());
      return *mid;
    }

    // one frame of the codec's input: type, length, body
    QByteArray frame (char type, QByteArray const& body)
    {
      char length[4];
      qToLittleEndian<quint32> (body.size (), length);
      return QByteArray (1, type) + QByteArray (length, 4) + body;
    }

    QByteArray control (QJsonObject const& message)
    {
      return frame (0x02, QJsonDocument {message}.toJson (QJsonDocument::Compact));
    }
  }

  bool read_wav (QString const& path, Samples& samples, QString * error)
  {
    auto const complain = [&] (QString const& what) {
      if (error) *error = QFileInfo {path}.fileName () + ": " + what;
      return false;
    };
    QFile file {path};
    if (!file.open (QIODevice::ReadOnly)) return complain (file.errorString ());
    auto const header = file.read (12);
    if (header.size () != 12 || !header.startsWith ("RIFF") || header.mid (8) != "WAVE")
      return complain (QObject::tr ("not a WAV file"));
    bool format_ok {false};
    while (!file.atEnd ())
      {
        auto const chunk = file.read (8);
        if (chunk.size () != 8) break;
        auto const size = qFromLittleEndian<quint32> (chunk.constData () + 4);
        if (chunk.startsWith ("fmt "))
          {
            auto const f = file.read (size + (size & 1));
            format_ok = f.size () >= 16
              && qFromLittleEndian<quint16> (f.constData ()) == 1
              && qFromLittleEndian<quint16> (f.constData () + 2) == 1
              && qFromLittleEndian<quint32> (f.constData () + 4) == sample_rate
              && qFromLittleEndian<quint16> (f.constData () + 14) == 16;
          }
        else if (chunk.startsWith ("data"))
          {
            if (!format_ok) break;
            auto const data = file.read (size);
            // an interrupted recording; with no audio the codec never answers
            if (size < 2 || data.size () != qint64 (size))
              return complain (QObject::tr ("the recording is empty or cut off"));
            samples.resize (data.size () / 2);
            for (int i = 0; i < samples.size (); ++i)
              samples[i] = qFromLittleEndian<qint16> (data.constData () + 2 * i);
            return true;
          }
        else if (!file.seek (file.pos () + size + (size & 1))) break;
      }
    return complain (QObject::tr ("need a 12000 Hz, 16-bit, mono WAV file"));
  }

  bool write_wav (QString const& path, Samples const& samples)
  {
    QByteArray out (44 + 2 * samples.size (), '\0');
    auto * p = out.data ();
    std::copy_n ("RIFF", 4, p);
    qToLittleEndian<quint32> (out.size () - 8, p + 4);
    std::copy_n ("WAVEfmt ", 8, p + 8);
    qToLittleEndian<quint32> (16, p + 16);
    qToLittleEndian<quint16> (1, p + 20);
    qToLittleEndian<quint16> (1, p + 22);
    qToLittleEndian<quint32> (sample_rate, p + 24);
    qToLittleEndian<quint32> (2 * sample_rate, p + 28);
    qToLittleEndian<quint16> (2, p + 32);
    qToLittleEndian<quint16> (16, p + 34);
    std::copy_n ("data", 4, p + 36);
    qToLittleEndian<quint32> (2 * samples.size (), p + 40);
    for (int i = 0; i < samples.size (); ++i) qToLittleEndian<qint16> (samples[i], p + 44 + 2 * i);
    QFile file {path};
    return file.open (QIODevice::WriteOnly) && file.write (out) == out.size ();
  }

  Samples degrade (Samples const& in, double db, double bandwidth, quint64 seed)
  {
    if (db <= 0. || in.isEmpty ()) return in;
    double p0 {0.};
    for (auto const x : in) p0 += double (x) * x;
    p0 /= in.size ();
    if (bandwidth > 0.) p0 *= 6000. / bandwidth;
    auto const s = std::sqrt (p0 * (std::pow (10., 0.1 * db) - 1.));
    auto const factor = p0 > 0. ? std::sqrt (p0 / (p0 + s * s)) : 1.;
    std::mt19937_64 generator {seed};
    Samples out (in.size ());
    for (int i = 0; i < in.size (); i += 2)
      {
        // Box-Muller, two normal deviates at a time
        auto const radius = std::sqrt (-2. * std::log (uniform (generator)));
        auto const angle = 2. * pi * uniform (generator);
        double const noise[2] {radius * std::cos (angle), radius * std::sin (angle)};
        for (int k = 0; k < 2 && i + k < in.size (); ++k)
          out[i + k] = static_cast<qint16> (qBound (-32768., std::round (factor * (in[i + k] + s * noise[k])), 32767.));
      }
    return out;
  }

  int noise_bandwidth (std::vector<Samples> const& recordings)
  {
    constexpr int n = 4096;
    std::vector<std::pair<Samples const *, int>> segments;
    std::vector<double> power;
    for (auto const& x : recordings)
      {
        for (int i = 0; i + n <= x.size (); i += n / 2)
          {
            double p {0.};
            for (int k = i; k < i + n; ++k) p += double (x[k]) * x[k];
            segments.emplace_back (&x, i);
            power.push_back (p);
          }
      }
    if (segments.empty ()) return 0;
    auto const floor = 0.01 * median (power);   // leave out silent stretches

    std::vector<std::vector<double>> spectra (n / 2 + 1);
    std::vector<std::complex<double>> work (n);
    for (size_t s = 0; s < segments.size (); ++s)
      {
        if (power[s] <= floor) continue;
        auto const * x = segments[s].first->constData () + segments[s].second;
        double mean {0.};
        for (int k = 0; k < n; ++k) mean += x[k];
        mean /= n;
        for (int k = 0; k < n; ++k) work[k] = (x[k] - mean) * (0.5 - 0.5 * std::cos (2. * pi * k / (n - 1)));
        fft (work);
        for (int k = 0; k <= n / 2; ++k) spectra[k].push_back (std::norm (work[k]));
      }
    if (spectra[0].empty ()) return 0;

    // the median over time ignores signals that come and go
    std::vector<double> psd (n / 2 + 1);
    double total {0.};
    for (int k = 0; k <= n / 2; ++k) total += psd[k] = median (spectra[k]);
    std::vector<double> smooth (psd.size ());
    for (int k = 0; k < int (psd.size ()); ++k)
      {
        for (int j = qMax (0, k - 4); j <= qMin (n / 2, k + 4); ++j) smooth[k] += psd[j] / 9.;
      }
    auto sorted = smooth;
    std::sort (sorted.begin (), sorted.end ());
    // the passband is everything within 6 dB of the upper level
    auto const threshold = sorted[sorted.size () * 95 / 100] / 4.;
    std::vector<double> passband;
    for (size_t k = 0; k < psd.size (); ++k) if (smooth[k] >= threshold) passband.push_back (psd[k]);
    auto const plateau = passband.empty () ? 0. : median (passband);
    if (plateau <= 0.) return 0;
    return qRound (qMin (6000., total * sample_rate / n / plateau));
  }

  QJsonObject configure_message (Settings const& s, QString const& utc)
  {
    auto const call = [] (QString const& text) {return text.trimmed ().toUpper ();};
    double const period = s.period;
    QJsonObject message {
      {"t", "configure"}, {"mode", "Q65"}, {"trperiod", period}, {"utc", utc},
      {"rxfreq", s.rx}, {"ntol", s.tol}, {"nfa", 200}, {"nfb", 4000},
      {"qso_progress_state", qMax (0, s.qso_progress)},
      {"mycall", call (s.my_call)}, {"mygrid", call (s.my_grid)},
      {"his_call", call (s.dx_call)}, {"his_grid", call (s.dx_grid)},
      // EME echoes arrive 2.5 s late, in every period; signals on time still decode
      {"eme_delay_seconds", 2.5},
      {"submode", QString {QChar {'A' + s.submode}}}};
    if (s.max_drift) message["max_drift_hz"] = s.max_drift;
    message["depth"] = s.depth;
    return message;
  }

  QString period_label (QString const& file_name)
  {
    static QRegularExpression const time {R"(\d{6}_(\d{4}(?:\d{2})?))"};
    auto digits = time.match (file_name).captured (1);
    digits = digits.leftJustified (6, '0');
    // the decoder refuses a time that isn't one: digits that only look like it
    if (!QTime::fromString (digits, "HHmmss").isValid ()) digits = "000000";
    return digits.mid (0, 2) + ':' + digits.mid (2, 2) + ':' + digits.mid (4, 2);
  }

  bool parse_decode (QJsonObject const& line, Decode& decode)
  {
    if (line.value ("t").toString () != "decode") return false;
    decode = {line.value ("snr").toInt (), line.value ("dt").toDouble (), line.value ("freq").toInt ()
              , line.value ("message").toString ().simplified ()};
    return true;
  }

  int progress_for (QString const& message)
  {
    auto const words = message.simplified ().toUpper ().split (' ');
    if (words.size () < 2 || "CQ" == words.front ()) return 0;
    auto const last = words.back ();
    if ("RRR" == last || "RR73" == last) return 3;
    if ("73" == last) return 4;
    static QRegularExpression const report {R"(^(R?)[+-]\d\d$)"};
    auto const match = report.match (last);
    if (!match.hasMatch ()) return 0;     // a grid: the answer to a CQ
    return match.captured (1).isEmpty () ? 1 : 2;
  }

  QString sender_of (QString const& message)
  {
    auto words = message.toUpper ().remove ('<').remove ('>').simplified ().split (' ');
    auto const is_call = [] (QString const& word) {
      static QRegularExpression const call {R"(^(?=.*[A-Z])(?=.*\d)[A-Z0-9/]{3,}$)"};
      return call.match (word).hasMatch ();
    };
    if (words.size () < 2) return {};
    if ("CQ" == words.front ())
      {
        // past a directed CQ's "DX", "EU" or "070"
        for (int i = 1; i < words.size (); ++i) if (is_call (words[i])) return words[i];
        return {};
      }
    // "TO FROM ...": anything else is free text
    return (is_call (words[0]) || "..." == words[0]) && is_call (words[1]) ? words[1] : QString {};
  }

  QString grid_of (QString const& message)
  {
    static QRegularExpression const grid {R"(^[A-R]{2}\d\d$)"};
    auto const last = message.simplified ().toUpper ().split (' ').back ();
    return "RR73" != last && grid.match (last).hasMatch () ? last : QString {};
  }

  bool same_station (QString const& a, QString const& b)
  {
    auto const base = [] (QString const& call) {
      QString longest;
      for (auto const& part : call.trimmed ().toUpper ().split ('/'))
        if (part.size () > longest.size ()) longest = part;
      return longest;
    };
    return base (a) == base (b);
  }

  double fitted (double db, double half, double width)
  {
    return 1. / (1. + std::exp ((db - half) / width));
  }

  bool fit_half (std::vector<Level> const& levels, double * db, double * fitted_width)
  {
    if (levels.size () < 2) return false;
    double low {levels.front ().db}, high {levels.front ().db};
    int hits {0};
    bool below {false}, above {false};
    for (auto const& l : levels)
      {
        low = qMin (low, l.db);
        high = qMax (high, l.db);
        hits += l.hits;
        below = below || 2 * l.hits < l.trials;
        above = above || 2 * l.hits > l.trials;
      }
    if (!hits || !below || !above) return false;
    // the midpoint is found to 0.02 dB: every fifth value, then around the best
    constexpr int coarse = 5;
    int const last = static_cast<int> (std::floor ((high - low + 1e-9) / 0.02));
    double best {-1e300};
    for (auto const width : {0.1, 0.15, 0.2, 0.3, 0.4, 0.5, 0.7, 1.0, 1.4, 2.0, 3.0})
      {
        auto const likelihood = [&] (int step) {
          auto const mid = low + 0.02 * step;
          double sum {0.};
          for (auto const& l : levels)
            {
              auto const p = qBound (1e-9, fitted (l.db, mid, width), 1. - 1e-9);
              sum += l.hits * std::log (p) + (l.trials - l.hits) * std::log (1. - p);
            }
          return sum;
        };
        int near {0};
        double highest {-1e300};
        for (int step = 0; ; step = qMin (step + coarse, last))
          {
            auto const value = likelihood (step);
            if (value > highest) highest = value, near = step;
            if (step == last) break;
          }
        for (int step = qMax (0, near - coarse); step <= qMin (last, near + coarse); ++step)
          {
            auto const value = likelihood (step);
            if (value > best)
              {
                best = value;
                if (db) *db = low + 0.02 * step;
                if (fitted_width) *fitted_width = width;
              }
          }
      }
    return true;
  }

  bool half_range (std::vector<Level> const& levels, double * low, double * high)
  {
    // all or nothing at every level would repeat the same counts each time
    auto const partial = [] (Level const& l) {return l.hits && l.hits < l.trials;};
    if (std::none_of (levels.cbegin (), levels.cend (), partial)) return false;
    constexpr int repeats = 300;
    std::mt19937_64 generator {1};
    std::vector<double> values;
    for (int r = 0; r < repeats; ++r)
      {
        auto sample = levels;
        for (auto& l : sample)
          {
            auto const p = !l.hits ? 0. : l.hits == l.trials ? 1. : (l.hits + 0.5) / (l.trials + 1.);
            l.hits = 0;
            for (int t = 0; t < l.trials; ++t) if (uniform (generator) <= p) ++l.hits;
          }
        double db {0.};
        if (fit_half (sample, &db)) values.push_back (db);
      }
    if (int (values.size ()) < repeats / 2) return false;
    std::sort (values.begin (), values.end ());
    *low = values[values.size () * 25 / 1000];
    *high = values[values.size () * 975 / 1000];
    return true;
  }

  std::vector<double> half_steps (std::vector<Level> const& levels, double step)
  {
    std::vector<double> out;
    int partial {0};
    for (auto const& l : levels) if (l.hits && l.hits < l.trials) ++partial;
    if (partial > 1) return out;
    for (size_t i = 0; i + 1 < levels.size (); ++i)
      {
        auto const& a = levels[i];
        auto const& b = levels[i + 1];
        bool const flat = (a.hits == a.trials && b.hits == b.trials) || (!a.hits && !b.hits);
        // with a partial level one halving will do; without, go on
        auto const wide = partial ? 0.75 * step : 0.4;
        if (!flat && b.db - a.db > wide) out.push_back ((a.db + b.db) / 2.);
      }
    return out;
  }

  void conclude (Result& result)
  {
    result.has_margin = fit_half (result.levels, &result.margin, &result.width);
    // a run stopped before its half steps would give a range too good to be true
    result.has_range = result.has_margin && half_steps (result.levels, result.step).empty ()
      && half_range (result.levels, &result.low, &result.high);
  }

  struct Sweep::Worker
  {
    QTemporaryDir dir;
    std::unique_ptr<QProcess> process;
    int number {0};             //!< the trial it is decoding
    bool busy {false};
    QByteArray errors;          //!< the end of what it wrote to standard error
    QVector<Decode> decodes;
  };

  Sweep::Sweep (QObject * parent)
    : QObject {parent}
  {
  }

  Sweep::~Sweep ()
  {
    stop ();
  }

  void Sweep::start (Settings const& settings, QString const& path)
  {
    stop ();
    settings_ = settings;
    settings_.expect = settings.expect.simplified ().toUpper ();
    automatic_ = settings_.qso_progress < 0;
    if (automatic_) settings_.qso_progress = progress_for (settings_.expect);
    signal_.clear ();
    result_ = Result {};
    db_ = 0.;
    next_ = done_ = 0;
    phase_ = Phase::clean;
    probed_ = 0.;
    halved_ = false;
    found_ = -1;
    half_.clear ();
    decodes_.clear ();
    running_ = true;
    QString error;
    if (!read_wav (path, signal_, &error)) return fail (error);
    // only one period is decoded, so only that may set the noise level
    auto const length = settings_.period * sample_rate;
    if (signal_.size () > length) signal_.resize (length);
    result_.path = path;
    result_.step = settings_.step;
    result_.file = QFileInfo {path}.fileName ();
    result_.bandwidth = settings_.bandwidth > 0 ? settings_.bandwidth : noise_bandwidth ({signal_});
    if (result_.bandwidth <= 0) return fail (tr ("Cannot measure the bandwidth of this recording: type a value in Bandwidth"));
    launch ();
  }

  void Sweep::stop ()
  {
    running_ = false;
    kill_all ();
  }

  void Sweep::kill_all ()
  {
    for (auto& worker : workers_)
      {
        if (!worker || !worker->process) continue;
        worker->process->disconnect (this);
        if (worker->process->state () != QProcess::NotRunning)
          {
            worker->process->kill ();
            worker->process->waitForFinished (2000);
          }
        // may be inside one of this process's own signals
        worker->process.release ()->deleteLater ();
      }
    workers_.clear ();
  }

  void Sweep::fail (QString const& what)
  {
    stop ();
    Q_EMIT failed (what);
  }

  int Sweep::trials_wanted () const
  {
    return Phase::clean == phase_ ? 1 : Phase::probe == phase_ ? probe_trials : settings_.trials;
  }

  void Sweep::start_steps (double db)
  {
    phase_ = Phase::steps;
    db_ = qBound (0., db, settings_.max_db);
    decodes_.clear ();
    next_ = done_ = 0;
    Q_EMIT first_step (db_);
    if (running_) launch ();
  }

  Sweep::Worker * Sweep::new_worker ()
  {
    workers_.push_back (std::make_unique<Worker> ());
    auto * worker = workers_.back ().get ();
    if (!worker->dir.isValid ()) return nullptr;
    worker->process = std::make_unique<QProcess> ();
    auto * process = worker->process.get ();
    auto environment = QProcessEnvironment::systemEnvironment ();
    environment.insert ("OMP_STACKSIZE", "10M");
    process->setProcessEnvironment (environment);
    process->setWorkingDirectory (worker->dir.path ());
    connect (process, &QProcess::readyReadStandardOutput, this, [this, worker] () {read_output (worker);});
    connect (process, &QProcess::readyReadStandardError, this, [worker] () {
      worker->errors = (worker->errors + worker->process->readAllStandardError ()).right (300);
    });
    connect (process, QOverload<int, QProcess::ExitStatus>::of (&QProcess::finished), this
             , [this, worker, process] (int code, QProcess::ExitStatus) {
      // queued: another decoder's end may already have removed this one
      auto const current = [worker, process] (std::unique_ptr<Worker> const& w) {
        return w.get () == worker && w->process.get () == process;
      };
      if (std::none_of (workers_.cbegin (), workers_.cend (), current)) return;
      fail (tr ("The decoder stopped with code %1 %2").arg (code).arg (QString::fromLocal8Bit (worker->errors)));
    }, Qt::QueuedConnection);
    connect (process, &QProcess::errorOccurred, this, [this, worker, process] (QProcess::ProcessError error) {
      // queued as above: the decoder may be gone by now
      auto const current = [worker, process] (std::unique_ptr<Worker> const& w) {
        return w.get () == worker && w->process.get () == process;
      };
      if (std::none_of (workers_.cbegin (), workers_.cend (), current)) return;
      if (QProcess::FailedToStart == error) fail (tr ("Cannot start the decoder: %1").arg (process->errorString ()));
    }, Qt::QueuedConnection);
    QStringList args {"-a", ".", "-t", "."};
    if (!settings_.share_dir.isEmpty ()) args << "-r" << QDir::toNativeSeparators (settings_.share_dir);
    process->start (settings_.codec, args);
    // the session header: int16, one channel, 12 kHz
    process->write (QByteArray ("WSJT\x00\x01\x0c\x00", 8));
    return worker;
  }

  void Sweep::send_trial (Worker * worker)
  {
    worker->busy = true;
    worker->number = next_++;
    worker->decodes.clear ();
    // the same trial and level always get the same noise
    auto const seed = quint64 (worker->number + 1) * 1000003u + quint64 (qRound (db_ * 100)) * 101u;
    auto const noisy = degrade (signal_, db_, result_.bandwidth, seed);
    auto message = configure_message (settings_, period_label (result_.file));
    // nothing carries over from the trial before
    message["clear_average"] = true;
    QByteArray audio (2 * noisy.size (), '\0');
    for (int i = 0; i < noisy.size (); ++i) qToLittleEndian<qint16> (noisy[i], audio.data () + 2 * i);
    worker->process->write (control (message) + frame (0x01, audio) + control ({{"t", "flush"}}));
  }

  void Sweep::launch ()
  {
    auto const wanted = trials_wanted ();
    for (size_t i = 0; running_ && next_ < wanted && i < workers_.size (); ++i)
      {
        if (workers_[i] && !workers_[i]->busy) send_trial (workers_[i].get ());
      }
    int live {0};
    for (auto const& worker : workers_) if (worker) ++live;
    while (running_ && next_ < wanted && live < qMax (1, settings_.workers))
      {
        auto * worker = new_worker ();
        if (!worker) return fail (tr ("Cannot create a temporary folder"));
        ++live;
        send_trial (worker);
      }
  }

  void Sweep::read_output (Worker * worker)
  {
    while (running_ && worker->process && worker->process->canReadLine ())
      {
        auto const text = worker->process->readLine ();
        auto const line = QJsonDocument::fromJson (text).object ();
        auto const type = line.value ("t").toString ();
        Decode decode;
        if (parse_decode (line, decode))
          {
            worker->decodes.push_back (decode);
          }
        else if ("error" == type)
          {
            return fail (tr ("The decoder reports %1").arg (QString::fromUtf8 (text.trimmed ())));
          }
        else if ("pass_skipped" == type)
          {
            // not counting it would pass for a signal that didn't decode
            return fail (tr ("The decoder skipped a decoding pass (%1), so the result could not be trusted."
                             " Closing other programs may help.").arg (line.value ("reason").toString ()));
          }
        else if ("decode_finished" == type && worker->busy)
          {
            return trial_done (worker);
          }
      }
  }

  void Sweep::trial_done (Worker * worker)
  {
    worker->busy = false;
    decodes_.push_back (worker->decodes);
    ++done_;
    if (Phase::steps == phase_) Q_EMIT progress (db_, done_, settings_.trials);
    if (!running_) return;
    if (done_ == trials_wanted ())
      {
        // leave the decoder's signal first
        QTimer::singleShot (0, this, [this] () {if (running_) level_complete ();});
      }
    else
      {
        launch ();
      }
  }

  void Sweep::level_complete ()
  {
    if (Phase::clean == phase_)
      {
        auto const& clean = decodes_.front ();
        if (result_.expect.isEmpty ()) result_.expect = settings_.expect;
        // some recordings only decode with the right state: try each in turn
        if (result_.expect.isEmpty () && clean.isEmpty () && automatic_ && settings_.qso_progress < 5)
          {
            ++settings_.qso_progress;
            decodes_.clear ();
            next_ = done_ = 0;
            return launch ();
          }
        if (result_.expect.isEmpty () && !clean.isEmpty ())
          {
            Decode const * best {nullptr};
            auto const near = [this] (Decode const& d) {return qAbs (d.freq - settings_.rx) <= qMax (settings_.tol, 20);};
            for (auto const& d : clean)
              {
                if (!best || (near (d) && !near (*best)) || (near (d) == near (*best) && d.snr > best->snr)) best = &d;
              }
            result_.expect = best->message;
          }
        bool decoded {false};
        for (auto const& d : clean)
          {
            if (d.message == result_.expect)
              {
                decoded = result_.clean_snr_valid = true;
                result_.clean_snr = d.snr;
                break;
              }
          }
        if (!decoded && found_ >= 0)
          {
            // the message needs the state that found it
            settings_.qso_progress = found_;
          }
        else if (!result_.clean_snr_valid)
          {
            // adding noise can't help, so there is nothing to measure
            QStringList found;
            for (auto const& d : clean) found << d.message;
            auto const expected = result_.expect;
            stop ();
            Q_EMIT not_decoded (expected, found);
            return;
          }
        if (automatic_ && found_ < 0 && progress_for (result_.expect) != settings_.qso_progress)
          {
            // the state the QSO would have been in, if the message still decodes
            found_ = settings_.qso_progress;
            settings_.qso_progress = progress_for (result_.expect);
            decodes_.clear ();
            next_ = done_ = 0;
            return launch ();
          }
        auto const sender = sender_of (result_.expect);
        if (!sender.isEmpty () && !same_station (sender, settings_.dx_call) && !settings_.accepted.contains (sender))
          {
            auto const message = result_.expect;
            stop ();
            Q_EMIT other_sender (message, sender);
            return;
          }
        result_.progress = qMax (0, settings_.qso_progress);
        decodes_.clear ();
        next_ = done_ = 0;
        Q_EMIT started (result_);
        if (!running_) return;
        if (settings_.start_db >= 0.) return start_steps (settings_.start_db);
        if (probe_step > settings_.max_db) return start_steps (0.);
        phase_ = Phase::probe;
        db_ = probe_step;
        return launch ();
      }

    Level level {db_, 0, trials_wanted (), 0.};
    for (auto const& decodes : decodes_)
      {
        bool hit {false};
        for (auto const& d : decodes)
          {
            if (!hit && d.message == result_.expect)
              {
                hit = true;
                ++level.hits;
                level.snr += d.snr;
              }
          }
      }
    if (Phase::probe == phase_)
      {
        if (level.hits == level.trials)
          {
            probed_ = db_;
            if (db_ + probe_step <= settings_.max_db)
              {
                db_ += probe_step;
                decodes_.clear ();
                next_ = done_ = 0;
                return launch ();
              }
          }
        // one step lower than that, on the grid of the steps
        return start_steps (std::floor ((probed_ - settings_.step) / settings_.step + 1e-9) * settings_.step);
      }
    if (level.hits) level.snr /= level.hits;
    auto const lower = [] (Level const& a, Level const& b) {return a.db < b.db;};
    result_.levels.insert (std::upper_bound (result_.levels.begin (), result_.levels.end (), level, lower), level);
    Q_EMIT level_done (level);
    if (!running_) return;

    decodes_.clear ();
    next_ = done_ = 0;
    if (!halved_)
      {
        // a start that was too high: come down until nearly everything decodes
        auto const& lowest = result_.levels.front ();
        if (lowest.db > 1e-9 && 10 * lowest.hits < 9 * lowest.trials)
          {
            db_ = qMax (0., lowest.db - settings_.step);
            return launch ();
          }
        // then up; more noise is pointless once a step gives no decodes at all
        auto const& highest = result_.levels.back ();
        db_ = highest.db + settings_.step;
        if (highest.hits && db_ <= settings_.max_db + 1e-9) return launch ();
        halved_ = true;
      }
    if (half_.empty ()) half_ = half_steps (result_.levels, settings_.step);
    if (!half_.empty ())
      {
        db_ = half_.back ();
        half_.pop_back ();
        return launch ();
      }

    conclude (result_);
    stop ();
    Q_EMIT finished (result_);
  }
}
