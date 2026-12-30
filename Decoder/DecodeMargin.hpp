// -*- Mode: C++ -*-
#ifndef WSJTX_DECODER_DECODE_MARGIN_HPP
#define WSJTX_DECODER_DECODE_MARGIN_HPP

#include <functional>
#include <memory>
#include <vector>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QJsonObject;

//! Decoding margin of a recording: how much noise can be added to it before
//! the chance of decoding it falls to one half.
//!
//! Noise is added as by "Degrade S/N of .wav file" (lib/degrade_snr.f90), many
//! independent noisy copies are made at each step, and the copies are decoded
//! by several wsjt-codec processes (doc/codec/interface.md).
namespace DecodeMargin
{
  constexpr int sample_rate = 12000;
  using Samples = QVector<qint16>;

  struct Settings
  {
    QString codec;              //!< path of the wsjt-codec executable
    QString share_dir;          //!< read-only data for it (ALLCALL7.TXT)
    int period {60};            //!< T/R period, s
    int submode {0};            //!< 0 = A
    int depth {3};              //!< 1..3
    int rx {1500};              //!< Hz
    int tol {100};              //!< Hz
    int qso_progress {-1};      //!< 0..5 (CQ, Tx1..Tx5 last sent); < 0 = from the message
    int max_drift {0};          //!< as Max Drift in the main window
    QString my_call, my_grid, dx_call, dx_grid;
    QString expect;             //!< message that counts; blank = find it
    QStringList accepted;       //!< senders not to ask about, though not dx_call
    int bandwidth {0};          //!< Hz; 0 = measure each recording
    double step {1.0};          //!< dB
    double start_db {-1.};      //!< first step; < 0 = found by short trial runs
    double max_db {40.0};       //!< most noise ever added
    int trials {30};
    int workers {1};            //!< decoders at once
  };

  struct Decode
  {
    int snr;
    double dt;
    int freq;
    QString message;
  };

  struct Level
  {
    double db;
    int hits;
    int trials;
    double snr;                 //!< mean reported SNR of the hits
  };

  struct Result
  {
    QString file;               //!< name of the recording
    QString path;               //!< and where it is
    QString expect;
    bool clean_snr_valid {false};
    int clean_snr {0};
    int bandwidth {0};
    int progress {0};           //!< the QSO state the decoder was given
    std::vector<Level> levels;
    double step {0.};           //!< between the levels, before any halving
    bool has_margin {false};
    double margin {0.};
    double width {0.};          //!< of the fitted curve, dB
    bool has_range {false};
    double low {0.};
    double high {0.};
  };

  bool read_wav (QString const& path, Samples&, QString * error);
  bool write_wav (QString const& path, Samples const&);

  //! Lower the S/N measured in `bandwidth` Hz by `db` dB. The same seed always
  //! gives the same noise.
  Samples degrade (Samples const&, double db, double bandwidth, quint64 seed);

  //! Equivalent noise bandwidth: total noise power divided by the noise power
  //! per Hz in the passband. 0 if the recordings are too short or silent.
  int noise_bandwidth (std::vector<Samples> const&);

  //! The configure message for one period labelled "HH:MM:SS".
  QJsonObject configure_message (Settings const&, QString const& utc);
  //! The label of a recording, from the time in its file name.
  QString period_label (QString const& file_name);
  //! The decode in a line of the codec's output; false for any other line.
  bool parse_decode (QJsonObject const&, Decode&);

  //! What the station receiving this message had last sent: 0 = CQ, 1..5 = Tx1..Tx5.
  int progress_for (QString const& message);
  //! The callsign that sent a message; empty if it can't be told.
  QString sender_of (QString const& message);
  //! The grid in a message, or empty.
  QString grid_of (QString const& message);
  //! The same station, allowing for prefixes and suffixes such as /P.
  bool same_station (QString const&, QString const&);
  //! Maximum-likelihood logistic fit; false if the levels do not straddle 50 %.
  bool fit_half (std::vector<Level> const&, double * db, double * width = nullptr);
  //! The fitted chance of decoding with `db` of noise added.
  double fitted (double db, double half, double width);
  //! 95 % range of that point from the counting statistics alone; false if
  //! every level is all or nothing, which says too little about the curve.
  bool half_range (std::vector<Level> const&, double * low, double * high);
  //! Where to add levels, half way between two that are there: a curve with
  //! no more than one level between all and none is too steep for the range to
  //! be trusted. With none at all, call again until the gap is 0.4 dB or less.
  //! The levels are in order of added noise.
  std::vector<double> half_steps (std::vector<Level> const&, double step);
  //! Margin and range from the levels of a result, complete or not; no range
  //! while half steps are still wanted.
  void conclude (Result&);

  //! Runs one recording without blocking the event loop.
  class Sweep final
    : public QObject
  {
    Q_OBJECT

  public:
    explicit Sweep (QObject * parent = nullptr);
    ~Sweep ();

    void start (Settings const&, QString const& path);
    void stop ();               //!< kills the decoders; nothing more is signalled
    bool running () const {return running_;}

  Q_SIGNALS:
    void started (DecodeMargin::Result const&);   //!< message, SNR and bandwidth known
    void first_step (double db);                  //!< where the steps will start
    void level_done (DecodeMargin::Level const&);
    void progress (double db, int done, int trials); //!< after each trial of a step
    void finished (DecodeMargin::Result const&);
    void failed (QString const&);
    //! The message doesn't decode even without added noise: other settings
    //! may cure it. `found` lists what did decode.
    void not_decoded (QString const& expected, QStringList const& found);
    //! The message was sent by another station than dx_call, so the decoder
    //! has been told to expect the wrong one. Nothing has been measured.
    void other_sender (QString const& message, QString const& sender);

  private:
    enum class Phase {clean, probe, steps}; //!< no noise; finding the start; counting
    struct Worker;
    int trials_wanted () const;
    void start_steps (double db);
    void launch ();
    Worker * new_worker ();
    void send_trial (Worker *);
    void read_output (Worker *);
    void trial_done (Worker *);
    void level_complete ();
    void fail (QString const&);
    void kill_all ();

    Settings settings_;
    Samples signal_;
    std::vector<std::unique_ptr<Worker>> workers_;
    Result result_;
    double db_ {0.};
    int next_ {0};              //!< next trial of this level to launch
    int done_ {0};
    Phase phase_ {Phase::clean};
    double probed_ {0.};        //!< most noise at which all the short runs decoded
    bool running_ {false};
    bool automatic_ {false};    //!< the QSO state follows the message
    int found_ {-1};            //!< state that decoded, while another is checked
    bool halved_ {false};       //!< the half steps have been chosen
    std::vector<double> half_;  //!< half steps still to measure
    QVector<QVector<Decode>> decodes_;
  };
}

#endif
