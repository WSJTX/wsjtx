// Simple bargraph meter
// Implemented by Edson Pereira PY2SDR

#include "meterwidget.h"
#include "Theme.hpp"

#include <QPainter>
#include <QPolygon>

#include "moc_meterwidget.cpp"

#define MAXDB 90

MeterWidget::MeterWidget(QWidget * parent)
  : QWidget {parent}
  , m_signal {0}
  , m_noisePeak {0}
  , m_sigPeak {0}
{
  for ( int i = 0; i < 10; i++ ) {
    signalQueue.enqueue(0);
  }
}

void MeterWidget::setValue(int value)
{
    m_signal = value;
    signalQueue.enqueue(value);
    signalQueue.dequeue();

    // Get signal peak
    int tmp = 0;
    for (int i = 0; i < signalQueue.size(); ++i) {
        if (signalQueue.at(i) > tmp)
            tmp = signalQueue.at(i);
    }
    m_noisePeak = tmp;

    update();
}

QSize MeterWidget::sizeHint () const
{
  return {10, 100};
}

void MeterWidget::paintEvent (QPaintEvent * event)
{
  QWidget::paintEvent (event);

  // Sanitize
  m_signal = m_signal < 0 ? 0 : m_signal;
  m_signal = m_signal > MAXDB ? MAXDB : m_signal;

  QPainter p {this};
  p.setPen (Qt::NoPen);

  auto const& target = contentsRect ();
  QRect r {QPoint {target.left (), static_cast<int> (target.top () + target.height () - m_signal / (double)MAXDB * target.height ())}
    , QPoint {target.right (), target.bottom ()}};
  QColor fill {85, 170, 85};
  QColor peakColor {Qt::black};
  if (m_sigPeak > 85) fill = Qt::red;
  else if (m_noisePeak < 15) fill = QColor {232, 81, 0};
  if (Theme::systemContrast ()) {
      auto const colors = Theme::systemColors (QPalette::Base, QPalette::Text);
      fill = colors.foreground;
      peakColor = colors.background;
  } else if (Theme::nightRendering ()) {
      fill = QColor {m_sigPeak > 85 ? 0xf8 : m_noisePeak < 15 ? 0x74 : 0xd0, 0, 0};
  }
  p.setBrush (fill);
  p.drawRect (r);

  if (m_noisePeak)
    {
      // Draw peak hold indicator
      auto peak = static_cast<int> (target.top () + target.height () - m_noisePeak / (double)MAXDB * target.height ());
      p.setBrush (peakColor);
      p.translate (target.left (), peak);
      p.drawPolygon (QPolygon {{{0, -4}, {0, 4}, {target.width (), 0}}});
    }
}

//
void MeterWidget::set_sigPeak(int value)
{
    m_sigPeak = value;
}
