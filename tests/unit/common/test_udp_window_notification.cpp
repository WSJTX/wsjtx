// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include "widgets/UdpWindowNotification.hpp"

namespace
{
  struct Window
  {
    Qt::WindowStates state;
    int restores = 0;
    int shows = 0;
    int raises = 0;
    int activations = 0;

    bool isMinimized () const { return state.testFlag (Qt::WindowMinimized); }
    Qt::WindowStates windowState () const { return state; }
    void setWindowState (Qt::WindowStates next) { state = next; ++restores; }
    void show () { ++shows; }
    void raise () { ++raises; }
    void activateWindow () { ++activations; }
  };
}

class TestUdpWindowNotification final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void acceptedRequest_data ()
  {
    QTest::addColumn<bool> ("notify");
    QTest::addColumn<bool> ("restore");
    QTest::newRow ("quiet") << false << false;
    QTest::newRow ("notify") << true << false;
    QTest::newRow ("restore") << false << true;
    QTest::newRow ("notify-and-restore") << true << true;
  }

  void acceptedRequest ()
  {
    QFETCH (bool, notify);
    QFETCH (bool, restore);
    for (auto state : {Qt::WindowStates {}, Qt::WindowStates {Qt::WindowMinimized},
                       Qt::WindowMinimized | Qt::WindowMaximized,
                       Qt::WindowMinimized | Qt::WindowFullScreen})
      {
        Window window {state};
        bool const minimized = window.isMinimized ();
        int alerts = 0;
        notifyUdpWindow (window, notify, restore, [&] { ++alerts; });

        QCOMPARE (alerts, int (notify));
        QCOMPARE (window.restores, int (minimized && restore));
        QCOMPARE (window.state, restore ? state & ~Qt::WindowMinimized : state);
        auto const bringToFront = notify && !window.isMinimized ();
        QCOMPARE (window.shows, int (bringToFront || (minimized && restore)));
        QCOMPARE (window.raises, int (bringToFront));
        QCOMPARE (window.activations, int (bringToFront));
      }
  }
};

QTEST_APPLESS_MAIN (TestUdpWindowNotification)
#include "test_udp_window_notification.moc"
