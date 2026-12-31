#ifndef DATA_DIRECTORIES_HPP_
#define DATA_DIRECTORIES_HPP_

#include <QDir>

struct DataDirectories final
{
  QDir writeable_data_dir;
  QDir data_dir;
};

#endif
