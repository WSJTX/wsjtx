#ifndef AUDIO_INPUT_RESAMPLER_HPP_
#define AUDIO_INPUT_RESAMPLER_HPP_

#include <QtGlobal>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// Near-unity clock correction on a continuous output grid, with source-domain gaps.
class AudioInputResampler
{
public:
  struct Gap
  {
    std::vector<qint16> prefix;
    quint64 omittedFrames {0};
    bool valid {true};
  };

  void reset ()
  {
    history_.fill (0);
    nonzero_ = 0;
    write_ = 0;
    phase_ = 0;
    step_ = unit;
    outputFrames_ = 0;
    valid_ = true;
  }

  bool valid () const { return valid_; }
  double step () const { return double (step_) / unit; }
  quint64 outputFrames () const { return outputFrames_; }

  // Includes samples awaiting filter lookahead; it does not add filter latency to UTC.
  long double mappedEndFrames () const
  {
    return static_cast<long double> (outputFrames_)
      - static_cast<long double> (phase_) / step_;
  }

  std::vector<qint16> process (qint16 const * samples, std::size_t frames, double step)
  {
    std::vector<qint16> result;
    if (!setStep (step) || (frames && !samples)
        || frames > (result.max_size () - 2 * halfWidth) / 2)
      {
        valid_ = false;
        return result;
      }
    if (frames) result.reserve (frames + frames / 99 + 2 * halfWidth);
    for (std::size_t i = 0; i < frames && valid_; ++i)
      {
        nonzero_ -= history_[write_] != 0;
        nonzero_ += samples[i] != 0;
        history_[write_] = samples[i];
        write_ = (write_ + 1) % history_.size ();
        phase_ -= unit;
        emitReady (&result);
      }
    return result;
  }

  Gap advanceGap (quint64 frames, double step)
  {
    Gap result;
    if (!setStep (step))
      {
        result.valid = false;
        return result;
      }
    std::array<qint16, 128> zero {};
    auto const edge = std::min<quint64> (frames, zero.size ());
    result.prefix = process (zero.data (), static_cast<std::size_t> (edge), step);
    frames -= edge;
    if (frames && frames <= zero.size () && valid_)
      {
        auto tail = process (zero.data (), static_cast<std::size_t> (frames), step);
        result.prefix.insert (result.prefix.end (), tail.begin (), tail.end ());
        frames = 0;
      }
    if (frames && valid_)
      {
        // All filter support is now zero. Keep the final lookahead pending for
        // subsequent PCM, and advance only the entirely silent interior.
        quint64 count {0};
        quint64 remainder {0};
        auto const boundary = quint64 (phase_ + halfWidth * unit);
        if (!divideFrames (frames, boundary, quint64 (step_), count, remainder)
            || (remainder && count == std::numeric_limits<quint64>::max ()))
          valid_ = false;
        else
          {
            if (remainder) ++count;
            if (count > std::numeric_limits<quint64>::max () - outputFrames_)
              valid_ = false;
            else
              {
                outputFrames_ += count;
                result.omittedFrames = count;
                phase_ = -halfWidth * unit + (remainder ? step_ - qint64 (remainder) : 0);
                write_ = (write_ + frames % history_.size ()) % history_.size ();
                auto const before = outputFrames_;
                emitReady (nullptr);
                result.omittedFrames += outputFrames_ - before;
              }
          }
      }
    result.valid = valid_;
    return result;
  }

private:
  static constexpr qint64 unit = qint64 {1} << 32;
  static constexpr int halfWidth = 16;
  static constexpr std::size_t phases = 1024;
  using Coefficients = std::array<std::array<double, 2 * halfWidth>, phases + 1>;

  bool setStep (double step)
  {
    if (!valid_ || !std::isfinite (step) || step < 0.99 || step > 1.01)
      {
        valid_ = false;
        return false;
      }
    step_ = std::llround (step * unit);
    return true;
  }

  static Coefficients const& coefficients ()
  {
    static Coefficients const table = [] {
      Coefficients value {};
      constexpr double pi = 3.1415926535897932384626433832795;
      for (std::size_t phase = 0; phase <= phases; ++phase)
        {
          double sum = 0;
          for (int tap = 0; tap < 2 * halfWidth; ++tap)
            {
              auto const distance = tap - (halfWidth - 1) - double (phase) / phases;
              auto const sinc = distance == 0 ? 1. : std::sin (pi * distance) / (pi * distance);
              auto const window = 0.42 + 0.5 * std::cos (pi * distance / halfWidth)
                + 0.08 * std::cos (2 * pi * distance / halfWidth);
              value[phase][tap] = sinc * window;
              sum += value[phase][tap];
            }
          for (auto& coefficient : value[phase]) coefficient /= sum;
        }
      value.front ().fill (0);
      value.front ()[halfWidth - 1] = 1;
      value.back ().fill (0);
      value.back ()[halfWidth] = 1;
      return value;
    } ();
    return table;
  }

  qint16 sample (int offset) const
  {
    auto index = int (write_) + offset;
    if (index < 0) index += int (history_.size ());
    return history_[std::size_t (index)];
  }

  void emitReady (std::vector<qint16> * output)
  {
    while (valid_)
      {
        auto frame = phase_ / unit;
        auto fraction = phase_ % unit;
        if (fraction < 0)
          {
            --frame;
            fraction += unit;
          }
        if ((!fraction && frame >= 0) || (fraction && frame + halfWidth >= 0)) return;
        if (outputFrames_ == std::numeric_limits<quint64>::max ())
          {
            valid_ = false;
            return;
          }
        if (output)
          {
            if (!nonzero_) output->push_back (0);
            else if (!fraction) output->push_back (sample (int (frame)));
            else
              {
                auto const scaled = quint64 (fraction) * phases;
                auto const index = std::size_t (scaled / unit);
                auto const blend = double (scaled % unit) / unit;
                auto const& table = coefficients ();
                double value = 0;
                for (int tap = 0; tap < 2 * halfWidth; ++tap)
                  value += sample (int (frame) + tap - (halfWidth - 1))
                    * (table[index][tap] + blend * (table[index + 1][tap] - table[index][tap]));
                output->push_back (qint16 (std::clamp (std::lround (value), -32768L, 32767L)));
              }
          }
        ++outputFrames_;
        phase_ += step_;
      }
  }

  // Divide a 96-bit frame count without platform-specific wide integer types.
  static bool divideFrames (quint64 frames, quint64 subtract, quint64 divisor,
                            quint64& quotient, quint64& remainder)
  {
    quint64 high = frames >> 32;
    quint64 low = frames << 32;
    if (low < subtract)
      {
        if (!high) return false;
        --high;
      }
    low -= subtract;
    quotient = 0;
    remainder = 0;
    for (int bit = 95; bit >= 0; --bit)
      {
        auto const digit = bit >= 64 ? (high >> (bit - 64)) & 1 : (low >> bit) & 1;
        remainder = remainder * 2 + digit;
        if (remainder >= divisor)
          {
            remainder -= divisor;
            if (bit >= 64) return false;
            quotient |= quint64 {1} << bit;
          }
      }
    return true;
  }

  std::array<qint16, 64> history_ {};
  unsigned nonzero_ {0};
  std::size_t write_ {0};
  qint64 phase_ {0};
  qint64 step_ {unit};
  quint64 outputFrames_ {0};
  bool valid_ {true};
};

#endif
