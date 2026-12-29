// A stand-in for wsjt-codec in test_decode_margin. It "decodes" a period when
// the 1500 Hz tone of the test recording still holds enough of the power, and
// gives up with code 3 if told that its own call is FAIL.
#include <cmath>
#include <cstdio>

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
  QByteArray read (int count)
  {
    QByteArray data (count, '\0');
    if (std::fread (data.data (), 1, count, stdin) != static_cast<size_t> (count)) std::exit (0);
    return data;
  }

  // the share of the power that is in the 1500 Hz tone
  double tone_share (QByteArray const& audio)
  {
    double const w = 2. * std::acos (-1.) * 1500. / 12000.;
    qsizetype const n = audio.size () / 2;
    double re {0.}, im {0.}, total {0.};
    for (qsizetype i = 0; i < n; ++i)
      {
        double const x = qFromLittleEndian<qint16> (audio.constData () + 2 * i);
        re += x * std::cos (w * i);
        im += x * std::sin (w * i);
        total += x * x;
      }
    return total > 0. ? 2. * (re * re + im * im) / n / total : 0.;
  }
}

int main ()
{
#ifdef _WIN32
  _setmode (_fileno (stdin), _O_BINARY);
#endif
  read (8);                     // the session header
  QByteArray audio;
  for (;;)
    {
      auto const head = read (5);
      auto const body = read (qFromLittleEndian<quint32> (head.constData () + 1));
      if (0x01 == head[0])
        {
          audio = body;
          continue;
        }
      auto const message = QJsonDocument::fromJson (body).object ();
      if ("configure" == message["t"].toString () && "FAIL" == message["mycall"].toString ()) return 3;
      if ("flush" != message["t"].toString ()) continue;
      // the share left after 4.5 dB of added noise in a 2500 Hz bandwidth
      if (tone_share (audio) > 0.1865)
        std::puts (R"({"t":"decode","snr":-20,"dt":0.1,"freq":1500,"message":"K1ABC G3XYZ -23"})");
      std::puts (R"({"t":"decode_finished"})");
      std::fflush (stdout);
    }
}
