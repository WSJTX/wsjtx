#ifndef TCI_PROTOCOL_HPP__
#define TCI_PROTOCOL_HPP__

#include <utility>

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace TciProtocol
{
  struct Command
  {
    QString name;
    QStringList args;
  };

  inline QString to_ascii_lower (QString text)
  {
    for (decltype (text.size ()) i = 0; i < text.size (); ++i)
      {
        auto const code = text.at (i).unicode ();
        if (code >= 'A' && code <= 'Z')
          {
            text[i] = QChar {static_cast<ushort> (code + ('a' - 'A'))};
          }
      }
    return text;
  }

  inline bool equals_ascii_case_insensitive (QString const& lhs, QLatin1String rhs)
  {
    if (lhs.size () != rhs.size ())
      {
        return false;
      }

    for (decltype (lhs.size ()) i = 0; i < lhs.size (); ++i)
      {
        auto lc = lhs.at (i).unicode ();
        auto rc = static_cast<ushort> (static_cast<unsigned char> (rhs.data ()[i]));
        if (lc >= 'A' && lc <= 'Z') lc += 'a' - 'A';
        if (rc >= 'A' && rc <= 'Z') rc += 'a' - 'A';
        if (lc != rc)
          {
            return false;
          }
      }
    return true;
  }

  inline bool parse_bool (QString const& text, bool * value)
  {
    if (!value)
      {
        return false;
      }

    if (equals_ascii_case_insensitive (text, QLatin1String {"true"}))
      {
        *value = true;
        return true;
      }
    if (equals_ascii_case_insensitive (text, QLatin1String {"false"}))
      {
        *value = false;
        return true;
      }
    return false;
  }

  inline bool parse_command (QString const& raw, Command * command)
  {
    if (!command || raw.isEmpty ())
      {
        return false;
      }

#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
    auto const skip_empty = Qt::SkipEmptyParts;
#else
    auto const skip_empty = QString::SkipEmptyParts;
#endif

    auto const separator = raw.indexOf (QLatin1Char {':'});
    if (separator < 0)
      {
        command->name = to_ascii_lower (raw);
        command->args.clear ();
        return true;
      }

    auto const name = raw.left (separator);
    if (name.isEmpty ())
      {
        return false;
      }

    command->name = to_ascii_lower (name);
    // Per TCI 2.1 section 4.7, empty arguments are discarded during parsing.
    command->args = raw.mid (separator + 1).split (QLatin1Char {','}, skip_empty);
    return true;
  }

  inline QVector<Command> parse_frame (QString const& frame)
  {
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
    auto const skip_empty = Qt::SkipEmptyParts;
#else
    auto const skip_empty = QString::SkipEmptyParts;
#endif

    QVector<Command> commands;
    auto const parts = frame.split (QLatin1Char {';'}, skip_empty);
    commands.reserve (parts.size ());
    for (auto const& part : parts)
      {
        Command parsed;
        if (parse_command (part, &parsed))
          {
            commands.append (std::move (parsed));
          }
      }
    return commands;
  }

  inline bool parse_frequency (QString const& text, quint64 * frequency)
  {
    if (!frequency || text.isEmpty ())
      {
        return false;
      }

    for (auto const character : text)
      {
        if (character < QLatin1Char {'0'} || character > QLatin1Char {'9'})
          {
            return false;
          }
      }

    bool ok {false};
    auto const parsed = text.toULongLong (&ok, 10);
    if (!ok)
      {
        return false;
      }

    *frequency = parsed;
    return true;
  }

  inline bool frequency_difference_exceeds (quint64 lhs, quint64 rhs, quint64 threshold)
  {
    return lhs > rhs ? lhs - rhs > threshold : rhs - lhs > threshold;
  }
}

#endif
