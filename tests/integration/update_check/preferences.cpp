#include "widgets/mainwindow.h"
#include "widgets/UpdateBanner.hpp"
#include "MultiSettings.hpp"
#include "ui_mainwindow.h"

#include <QEventLoop>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTemporaryFile>
#include <QToolButton>

QString MainWindow::checkUpdatePreferencesTest ()
{
  if (!m_automated_test || !m_config.is_dummy_rig () || m_updatePollTimer.isActive ())
    return "Update checks require an isolated, idle test instance.";
  if (!m_updateBanner->isHidden ()) return "The update banner was visible at startup.";
  auto * layout = ui->centralWidget->layout ();
  auto * splitter = ui->centralWidget->findChild<QSplitter *> ("decodes_splitter", Qt::FindDirectChildrenOnly);
  if (!layout || !splitter) return "Missing the central decode layout.";
  layout->activate ();
  auto const initialDecodesTop = splitter->y ();

  QString const stable_key {"UpdateCheckLastCheckedUtc-stable"};
  QString const beta_key {"UpdateCheckLastCheckedUtc-beta"};
  if (!m_multi_settings->common_value (stable_key).isValid ()
      || m_multi_settings->common_value (beta_key).isValid ()
      || m_multi_settings->common_value ("UpdateCheckLastCheckedUtc").isValid ())
    return "The legacy check timestamp must migrate only to the previously selected channel.";

  QTemporaryFile releases;
  QByteArray const payload {R"({"tag_name":"v3.4.0-beta1","prerelease":true})"};
  if (!releases.open () || releases.write (payload) != payload.size () || !releases.flush ())
    return "Could not write the update fixture.";
  releases.close ();
  auto const url = QUrl::fromLocalFile (releases.fileName ());
  m_updateChecker->set_releases_url (url);
  m_updateChecker->set_latest_release_url (url);
  m_guiTimer.stop ();
  QScopedValueRollback<bool> transmitting {m_transmitting, true};
  m_updatePollTimer.start ();

  auto preferences = [this] (bool enabled, QString const& channel) {
    Q_EMIT m_config.update_check_preferences_changed (enabled, channel);
  };
  auto waitUntil = [] (auto ready) {
    QEventLoop loop;
    QTimer poll;
    QObject::connect (&poll, &QTimer::timeout, &loop, [&] {if (ready ()) loop.quit ();});
    poll.start (20);
    QTimer::singleShot (15000, &loop, &QEventLoop::quit);
    if (!ready ()) loop.exec ();
    return ready ();
  };
  unsigned completed = 0;
  QObject scope;
  connect (m_updateChecker.data (), &UpdateChecker::check_completed_utc, &scope, [&] {++completed;});

  m_updateChecker->set_current_version (
    UpdateChecker::SemanticVersion::from_build_metadata (3, 3, 0, "DEVEL", ""));
  preferences (true, "beta");
  if (m_updateChecker->is_checking ()
      || completed != 0
      || m_multi_settings->common_value (beta_key).isValid ()
      || m_notifiedUpdateRelease
      || !m_updateBanner->isHidden ())
    return "Development builds must not dispatch background update checks or show the banner.";

  UpdateChecker::ReleaseInfo beta_release;
  beta_release.version_string = QStringLiteral ("3.4.0-beta1");
  beta_release.version = UpdateChecker::SemanticVersion::parse (beta_release.version_string);
  beta_release.prerelease = true;
  if (shouldNotifyBackgroundUpdate (beta_release))
    return "Development builds must suppress background update notifications.";

  preferences (false, "stable");
  m_updateChecker->set_current_version (UpdateChecker::SemanticVersion::parse ("3.3.0"));

  preferences (true, "stable");
  if (m_updateChecker->is_checking ()) return "Re-enabling a freshly checked channel dispatched a request.";
  preferences (true, "beta");
  if (!m_updateChecker->is_checking () || !m_multi_settings->common_value (beta_key).isValid ())
    return "Switching to an unchecked channel did not dispatch and record its attempt.";
  if (!waitUntil ([&] {return completed == 1;})) return "The Beta check did not complete.";
  if (!m_notifiedUpdateRelease || !m_updateBanner->isHidden ())
    return "The new release must be pending and its banner hidden during TX.";
  m_transmitting = false;
  if (!waitUntil ([&] {return m_updateBanner->isVisible ();})
      || m_updateBanner->release ().version_string != "3.4.0-beta1")
    return "The pending release did not appear after TX ended.";

  preferences (true, "stable");
  layout->activate ();
  if (m_updateChecker->is_checking () || !m_updateBanner->isHidden ()
      || splitter->y () != initialDecodesTop)
    return "Returning to fresh Stable should clear the Beta banner without another check.";
  preferences (false, "stable");
  auto const old = QDateTime::currentDateTimeUtc ().addDays (-2).toString (Qt::ISODate);
  m_multi_settings->set_common_value (beta_key, old);
  preferences (false, "beta");
  if (m_updateChecker->is_checking ()) return "Changing channel while disabled dispatched a request.";
  preferences (true, "beta");
  if (!m_updateChecker->is_checking () || !waitUntil ([&] {return completed == 2;}))
    return "Re-enabling an overdue channel did not complete a fresh check.";

  auto * dismiss = m_updateBanner->findChild<QToolButton *> ();
  if (!dismiss || !dismiss->isVisible ()) return "The new notification has no dismiss button.";
  dismiss->click ();
  layout->activate ();
  if (!m_updateBanner->isHidden () || splitter->y () != initialDecodesTop
      || m_notifiedUpdateRelease || shouldNotifyBackgroundUpdate (beta_release))
    return "Dismissing the notification left the row or release active.";

  UpdateChecker::ReleaseInfo next;
  next.version_string = QStringLiteral ("3.4.0");
  next.version = UpdateChecker::SemanticVersion::parse (next.version_string);
  Q_EMIT m_updateChecker->update_available (next, false);
  QPushButton * skip = nullptr;
  for (auto * button : m_updateBanner->findChildren<QPushButton *> ())
    if (button->text () == UpdateBanner::tr ("Skip This Version")) skip = button;
  if (!skip || !skip->isVisible ()) return "The next notification has no skip button.";
  skip->click ();
  layout->activate ();
  if (!m_updateBanner->isHidden () || splitter->y () != initialDecodesTop
      || m_notifiedUpdateRelease || shouldNotifyBackgroundUpdate (next))
    return "Skipping the release left the row or release active.";
  return {};
}
