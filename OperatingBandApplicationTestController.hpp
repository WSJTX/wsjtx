// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OPERATING_BAND_APPLICATION_TEST_CONTROLLER_HPP
#define OPERATING_BAND_APPLICATION_TEST_CONTROLLER_HPP

#include <functional>
#include <QObject>
#include <QString>
#include <QTimer>
#include "Radio.hpp"

class DecoderBackend;
class MainWindow;
class QSettings;

class OperatingBandApplicationTestController final : public QObject
{
public:
  OperatingBandApplicationTestController (MainWindow *, DecoderBackend *, QObject * parent = nullptr);
  static void stopFixtures ();
  static QString prepareSettings (QSettings *);
  void begin ();
  bool succeeded () const {return succeeded_;}

private:
  void prepare ();
  bool run ();
  bool startupRxOffset ();
  bool echoReady () const;
  bool echoMeasurements ();
  bool echoTune ();
  bool tuneAndSettings ();
  bool spectrumGraphs ();
  bool dopplerTracking ();
  void startTransverterStartup ();
  void sampleTransverterStartup ();
  void pollTransverterStartup ();
  void finishTransverterStartup ();
  bool refusedStationOffset ();
  bool rxOffsetTransitions ();
  bool callRosterReception ();
  bool filtering ();
  bool dialFrequencyControls ();
  bool radioIqDial ();
  bool queuedDialSteps ();
  bool editorRequests ();
  bool rendering ();
  bool modeEntry ();
  bool mskModeExit ();
  bool modalObservation ();
  bool transitions ();
  bool hopping ();
  bool wsprRecording ();
  bool reporting ();
  bool rigFailureConfigurationsMenu ();
  bool setFrequency (Radio::Frequency, bool band_selection = false);
  bool waitForFrequency (std::function<bool()> const&, QString const&);
  bool waitUntil (std::function<bool()> const&, QString const&);
  bool enter (QString const&, Radio::Frequency);
  bool require (bool, QString const&);
  void finish (bool, QString const&);

  MainWindow * window_;
  DecoderBackend * backend_;
  QTimer retry_;
  QTimer timeout_;
  QString scenario_;
  bool finished_ {false};
  bool succeeded_ {false};
  bool echo_startup_ {false};
  bool echo_no_restore_ {false};
  bool unavailable_mode_startup_ {false};
  qint64 echo_stable_since_ {0};
  qint64 probe_start_ {0};
  bool transverter_startup_ {false};
  QString const rx_offset_mode_;
  QTimer sampler_;
  QString last_sample_;
  QString sample_log_;
  qint64 sample_start_ms_ {0};
  qint64 last_change_ms_ {0};
};

#endif
