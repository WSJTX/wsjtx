#ifndef CALL3_HPP
#define CALL3_HPP

#include <functional>
#include <QString>

class QDir;

namespace Call3
{
  QString lookup (QDir const& directory, QString const& call);

  // Return an error message on failure. Declining a replacement leaves both files untouched.
  QString update (QDir const& directory, QString call, QString grid,
                  std::function<bool (QString const&)> const& confirmReplacement);
}

#endif
