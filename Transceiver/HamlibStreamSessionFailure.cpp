#include "HamlibStreamSession.hpp"

#include <hamlib/rig.h>

HamlibStreamSession::FailureKind HamlibStreamSession::backendFailureKind (int result)
{
  return result == -RIG_ESECURITY || result == RIG_ESECURITY
    ? FailureKind::Authentication : FailureKind::Backend;
}

QString HamlibStreamSession::backendFailureMessage (int result, QString const& operation)
{
  if (backendFailureKind (result) == FailureKind::Authentication)
    return tr ("Hamlib authentication failed while %1. Check the network "
               "username/password in Settings > Radio and the radio network settings.")
      .arg (operation);
  return tr ("Hamlib error: %1 while %2")
    .arg (QString::fromLocal8Bit (rigerror (result))).arg (operation);
}
