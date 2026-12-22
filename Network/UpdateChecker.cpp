#include "UpdateChecker.hpp"

#include <tuple>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSysInfo>

#include "wsjtx_config.h"

namespace
{
  constexpr char default_releases_api_url[]
  {
#ifdef WSJT_UPDATE_RELEASES_API_URL
    WSJT_UPDATE_RELEASES_API_URL
#else
    "https://api.github.com/repos/WSJTX/wsjtx/releases?per_page=20"
#endif
  };

  QString https_release_link (QJsonValue const& value)
  {
    QUrl const url {value.toString ().trimmed (), QUrl::StrictMode};
    if (!url.isValid () || url.scheme () != QLatin1String ("https") || url.host ().isEmpty ())
      return {};
    return url.toString (QUrl::FullyEncoded);
  }

  QString current_release_channel_string ()
  {
#ifdef WSJT_RELEASE_CHANNEL
    return QString::fromLatin1 (WSJT_RELEASE_CHANNEL);
#else
    return QString {};
#endif
  }

  QString current_prerelease_number_string ()
  {
#ifdef WSJT_PRERELEASE_NUMBER
    return QString::fromLatin1 (WSJT_PRERELEASE_NUMBER);
#else
    return QString {};
#endif
  }

  QString normalized_prerelease_tag (UpdateChecker::SemanticVersion::PrereleaseKind kind,
                                     int number,
                                     QString const& fallback_tag)
  {
    switch (kind)
      {
      case UpdateChecker::SemanticVersion::PrereleaseKind::Devel:
        return number > 0 ? QStringLiteral ("devel%1").arg (number) : QStringLiteral ("devel");
      case UpdateChecker::SemanticVersion::PrereleaseKind::Alpha:
        return number > 0 ? QStringLiteral ("alpha%1").arg (number) : QStringLiteral ("alpha");
      case UpdateChecker::SemanticVersion::PrereleaseKind::Beta:
        return number > 0 ? QStringLiteral ("beta%1").arg (number) : QStringLiteral ("beta");
      case UpdateChecker::SemanticVersion::PrereleaseKind::Rc:
        return number > 0 ? QStringLiteral ("rc%1").arg (number) : QStringLiteral ("rc");
      case UpdateChecker::SemanticVersion::PrereleaseKind::Other:
        return fallback_tag;
      case UpdateChecker::SemanticVersion::PrereleaseKind::None:
        return QString {};
      }
    return QString {};
  }
}

QString UpdateChecker::SemanticVersion::normalized_string () const
{
  if (!valid) return QString {};
  auto base = QStringLiteral ("%1.%2.%3").arg (major).arg (minor).arg (patch);
  auto const pre = normalized_prerelease_tag (prerelease_kind, prerelease_number, prerelease_tag);
  if (!pre.isEmpty ())
    {
      base += QLatin1Char ('-') + pre;
    }
  return base;
}

UpdateChecker::SemanticVersion UpdateChecker::SemanticVersion::parse (QString const& version_or_tag)
{
  SemanticVersion result;
  auto trimmed = version_or_tag.trimmed ();
  if (trimmed.startsWith (QLatin1Char ('v'), Qt::CaseInsensitive))
    {
      trimmed.remove (0, 1);
    }

  // Match X.Y.Z with optional -prerelease (ignoring optional +build metadata).
  static QRegularExpression const re {
    QStringLiteral ("^(\\d+)\\.(\\d+)\\.(\\d+)(?:-([0-9A-Za-z.-]+))?(?:\\+[0-9A-Za-z.-]+)?$")
  };
  auto const match = re.match (trimmed);
  if (!match.hasMatch ()) return result;

  bool ok_major {false};
  bool ok_minor {false};
  bool ok_patch {false};
  result.major = match.captured (1).toInt (&ok_major);
  result.minor = match.captured (2).toInt (&ok_minor);
  result.patch = match.captured (3).toInt (&ok_patch);
  if (!ok_major || !ok_minor || !ok_patch) return SemanticVersion {};

  auto const pre = match.captured (4).trimmed ();
  if (!pre.isEmpty ())
    {
      static QRegularExpression const pre_re {
        QStringLiteral ("^([A-Za-z]+)[._-]?(\\d*)$")
      };
      auto const pre_match = pre_re.match (pre);
      if (pre_match.hasMatch ())
        {
          auto const label = pre_match.captured (1).toLower ();
          auto const num_str = pre_match.captured (2);
          int const num = num_str.isEmpty () ? 0 : num_str.toInt ();
          if (label == QLatin1String ("devel") || label == QLatin1String ("dev"))
            {
              result.prerelease_kind = PrereleaseKind::Devel;
              result.prerelease_number = num;
            }
          else if (label == QLatin1String ("alpha") || label == QLatin1String ("a"))
            {
              result.prerelease_kind = PrereleaseKind::Alpha;
              result.prerelease_number = num;
            }
          else if (label == QLatin1String ("beta") || label == QLatin1String ("b"))
            {
              result.prerelease_kind = PrereleaseKind::Beta;
              result.prerelease_number = num;
            }
          else if (label == QLatin1String ("rc"))
            {
              result.prerelease_kind = PrereleaseKind::Rc;
              result.prerelease_number = num;
            }
          else
            {
              result.prerelease_kind = PrereleaseKind::Other;
              result.prerelease_number = num;
              result.prerelease_tag = pre.toLower ();
            }
        }
      else
        {
          result.prerelease_kind = PrereleaseKind::Other;
          result.prerelease_tag = pre.toLower ();
        }
    }

  result.valid = true;
  return result;
}

UpdateChecker::SemanticVersion UpdateChecker::SemanticVersion::from_build_metadata (
  int major, int minor, int patch,
  QString const& release_channel,
  QString const& prerelease_number)
{
  SemanticVersion result;
  result.major = major;
  result.minor = minor;
  result.patch = patch;

  auto const ch = release_channel.trimmed ().toUpper ();
  bool ok {false};
  int const num = prerelease_number.trimmed ().toInt (&ok);

  if (ch == QLatin1String ("BETA"))
    {
      result.prerelease_kind = PrereleaseKind::Beta;
      result.prerelease_number = ok ? num : 0;
    }
  else if (ch == QLatin1String ("RC"))
    {
      result.prerelease_kind = PrereleaseKind::Rc;
      result.prerelease_number = ok ? num : 0;
    }
  else if (ch == QLatin1String ("DEVEL"))
    {
      // Development builds sort before alpha/beta of the same X.Y.Z target version.
      result.prerelease_kind = PrereleaseKind::Devel;
      result.prerelease_number = 0;
    }
  else
    {
      result.prerelease_kind = PrereleaseKind::None;
      result.prerelease_number = 0;
    }

  result.valid = true;
  return result;
}

UpdateChecker::SemanticVersion UpdateChecker::SemanticVersion::current_build_version ()
{
  return from_build_metadata (PROJECT_VERSION_MAJOR,
                              PROJECT_VERSION_MINOR,
                              PROJECT_VERSION_PATCH,
                              current_release_channel_string (),
                              current_prerelease_number_string ());
}

bool operator == (UpdateChecker::SemanticVersion const& lhs,
                  UpdateChecker::SemanticVersion const& rhs)
{
  return lhs.valid == rhs.valid
    && lhs.major == rhs.major
    && lhs.minor == rhs.minor
    && lhs.patch == rhs.patch
    && lhs.prerelease_kind == rhs.prerelease_kind
    && lhs.prerelease_number == rhs.prerelease_number
    && lhs.prerelease_tag == rhs.prerelease_tag;
}

bool operator < (UpdateChecker::SemanticVersion const& lhs,
                 UpdateChecker::SemanticVersion const& rhs)
{
  return std::tie (lhs.major, lhs.minor, lhs.patch,
                   lhs.prerelease_kind, lhs.prerelease_number, lhs.prerelease_tag)
    < std::tie (rhs.major, rhs.minor, rhs.patch,
                rhs.prerelease_kind, rhs.prerelease_number, rhs.prerelease_tag);
}

UpdateChecker::UpdateChecker (QNetworkAccessManager * network_manager, QObject * parent)
  : QObject {parent}
  , network_manager_ {network_manager ? network_manager : new QNetworkAccessManager {this}}
  , releases_url_ {QString::fromLatin1 (default_releases_api_url)}
  , current_version_ {SemanticVersion::current_build_version ()}
{
  timeout_timer_.setSingleShot (true);
  connect (&timeout_timer_, &QTimer::timeout, this, &UpdateChecker::handle_timeout);
}

UpdateChecker::~UpdateChecker ()
{
  abort ();
}

void UpdateChecker::set_releases_url (QUrl const& url)
{
  releases_url_ = url;
}

void UpdateChecker::set_latest_release_url (QUrl const& url)
{
  latest_release_url_ = url;
}

QUrl UpdateChecker::endpoint_url_for_channel (Channel channel) const
{
  if (channel == Channel::Stable)
    {
      if (latest_release_url_.isValid () && !latest_release_url_.isEmpty ())
        {
          return latest_release_url_;
        }
      auto derived = releases_url_;
      auto path = derived.path ();
      if (path.endsWith (QLatin1String ("/releases")))
        {
          derived.setPath (path + QStringLiteral ("/latest"));
          derived.setQuery (QString {});
          return derived;
        }
    }
  return releases_url_;
}

void UpdateChecker::set_current_version (SemanticVersion const& version)
{
  current_version_ = version;
}

void UpdateChecker::set_cached_etag (QString const& etag)
{
  cached_etag_ = etag;
}

bool UpdateChecker::is_checking () const
{
  return !reply_.isNull ();
}

void UpdateChecker::abort ()
{
  timeout_timer_.stop ();
  if (reply_)
    {
      reply_->disconnect (this);
      reply_->abort ();
      reply_->deleteLater ();
      reply_.clear ();
    }
}

void UpdateChecker::check_for_updates (Channel channel, bool manual)
{
  if (!manual && current_version_.is_devel ())
    {
      return;
    }

  if (!network_manager_)
    {
      Q_EMIT check_failed (tr ("Network access is unavailable."), manual);
      return;
    }

  if (reply_)
    {
      // If a manual check arrives while a background check is in flight on the
      // same channel, promote it so the user gets feedback. If the channel
      // differs, replace the background check with the requested manual check.
      if (manual)
        {
          if (active_channel_ == channel)
            {
              active_manual_ = true;
              return;
            }
          abort ();
        }
      else
        {
          return;
        }
    }

  auto const target_url = endpoint_url_for_channel (channel);
  active_url_ = target_url;
  active_channel_ = channel;
  active_manual_ = manual;
  active_uses_latest_endpoint_ = (channel == Channel::Stable)
    && (target_url == latest_release_url_
        || target_url.path ().endsWith (QLatin1String ("/releases/latest")));
  timed_out_ = false;

  QNetworkRequest request {target_url};
  request.setRawHeader ("Accept", "application/vnd.github+json");
  request.setRawHeader ("X-GitHub-Api-Version", "2022-11-28");
  auto const user_agent = QStringLiteral ("WSJT-X/%1").arg (current_version_.normalized_string ());
  request.setRawHeader ("User-Agent", user_agent.toUtf8 ());
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
  request.setAttribute (QNetworkRequest::RedirectPolicyAttribute,
                        QNetworkRequest::NoLessSafeRedirectPolicy);
#else
  request.setAttribute (QNetworkRequest::FollowRedirectsAttribute, true);
#endif

  // Only send If-None-Match when we have the matching response payload in
  // memory; otherwise a 304 would have no release metadata to evaluate.
  if (!cached_etag_.isEmpty () && !cached_payload_.isEmpty () && cached_url_ == target_url)
    {
      request.setRawHeader ("If-None-Match", cached_etag_.toUtf8 ());
    }

  reply_ = network_manager_->get (request);
  connect (reply_, &QNetworkReply::finished, this, &UpdateChecker::handle_reply_finished);
  timeout_timer_.start (request_timeout_ms);
}

void UpdateChecker::handle_timeout ()
{
  if (!reply_) return;
  timed_out_ = true;
  reply_->abort ();
}

void UpdateChecker::handle_reply_finished ()
{
  timeout_timer_.stop ();
  QPointer<QNetworkReply> reply = reply_;
  reply_.clear ();
  if (!reply) return;

  bool const manual = active_manual_;
  auto const channel = active_channel_;
  auto const url = active_url_;
  auto const now_utc = QDateTime::currentDateTimeUtc ();

  int const status_code = reply->attribute (QNetworkRequest::HttpStatusCodeAttribute).toInt ();
  auto const etag = QString::fromUtf8 (reply->rawHeader ("ETag")).trimmed ();
  auto const net_error = reply->error ();
  auto const net_error_string = reply->errorString ();
  auto const payload = reply->readAll ();
  reply->deleteLater ();

  if (timed_out_)
    {
      Q_EMIT check_failed (tr ("The update check timed out."), manual);
      return;
    }

  if (status_code == 304)
    {
      if (!cached_payload_.isEmpty () && cached_url_ == active_url_)
        {
          if (process_payload (cached_payload_, manual))
            {
              Q_EMIT check_completed_utc (now_utc, channel);
            }
        }
      else
        {
          Q_EMIT check_failed (tr ("Received an uncached 304 response while checking for updates."), manual);
        }
      return;
    }

  // GitHub returns 404 for /releases/latest when a repository has no published
  // non-prerelease (GA) release yet.
  if (status_code == 404 && active_uses_latest_endpoint_)
    {
      Q_EMIT check_completed_utc (now_utc, channel);
      Q_EMIT no_update_available (manual, tr ("Couldn't find a stable release on GitHub."));
      return;
    }

  if (net_error != QNetworkReply::NoError)
    {
      if (status_code == 403 || status_code == 429)
        {
          Q_EMIT check_failed (tr ("GitHub API rate limit exceeded. Please try again later."), manual);
        }
      else
        {
          Q_EMIT check_failed (tr ("Could not check for updates: %1").arg (net_error_string), manual);
        }
      return;
    }

  if (status_code != 0 && (status_code < 200 || status_code >= 300))
    {
      Q_EMIT check_failed (tr ("Unexpected HTTP status %1 while checking for updates.").arg (status_code), manual);
      return;
    }

  // Validate and process the payload before committing cache state so invalid
  // responses never poison the ETag/payload cache.
  if (process_payload (payload, manual))
    {
      cached_url_ = url;
      cached_etag_ = etag;
      cached_payload_ = payload;
      Q_EMIT check_completed_utc (now_utc, channel);
    }
}

bool UpdateChecker::process_payload (QByteArray const& payload, bool manual)
{
  QString parse_error;
  auto const best = select_best_release (payload,
                                         current_version_,
                                         active_channel_,
                                         current_platform_os_key (),
                                         current_platform_arch_key (),
                                         &parse_error);
  if (!parse_error.isEmpty ())
    {
      Q_EMIT check_failed (parse_error, manual);
      return false;
    }

  if (best.has_value ())
    {
      Q_EMIT update_available (*best, manual);
    }
  else
    {
      Q_EMIT no_update_available (manual, active_channel_ == Channel::Stable
        ? tr ("No newer stable release is available.")
        : tr ("You are running the latest version of WSJT-X (%1).").arg (current_version_.normalized_string ()));
    }
  return true;
}

UpdateChecker::Channel UpdateChecker::default_channel_for_build (QString const& release_channel)
{
  auto const ch = release_channel.trimmed ().toUpper ();
  if (ch == QLatin1String ("BETA") || ch == QLatin1String ("RC") || ch == QLatin1String ("DEVEL"))
    {
      return Channel::Beta;
    }
  return Channel::Stable;
}

UpdateChecker::Channel UpdateChecker::default_channel_for_current_build ()
{
  return default_channel_for_build (current_release_channel_string ());
}

QString UpdateChecker::channel_to_key (Channel channel)
{
  switch (channel)
    {
    case Channel::Stable: return QStringLiteral ("stable");
    case Channel::Beta: return QStringLiteral ("beta");
    }
  return QStringLiteral ("stable");
}

UpdateChecker::Channel UpdateChecker::channel_from_key (QString const& key, Channel fallback)
{
  auto const normalized = key.trimmed ().toLower ();
  if (normalized == QLatin1String ("stable")) return Channel::Stable;
  if (normalized == QLatin1String ("beta")) return Channel::Beta;
  return fallback;
}

bool UpdateChecker::is_check_due (QDateTime const& last_check_utc, QDateTime const& now_utc)
{
  if (!now_utc.isValid ()) return false;
  if (!last_check_utc.isValid () || last_check_utc > now_utc) return true;
  return last_check_utc.secsTo (now_utc) >= check_interval_seconds;
}

QString UpdateChecker::format_release_notes_for_display (QString const& raw_notes)
{
  auto normalized = raw_notes;
  normalized.replace (QStringLiteral ("\r\n"), QStringLiteral ("\n"));
  normalized = normalized.trimmed ();
  if (normalized.isEmpty ()) return normalized;

  // WSJT-X GitHub release bodies prepend a "## Quick Downloads" section
  // followed by "---" and the change list. Since UpdateDialog already offers
  // a platform-specific Download button and a Release Page button, lead with
  // the actual changes when that layout is present.
  static QRegularExpression const quick_downloads_re {
    QStringLiteral ("^##\\s+Quick\\s+Downloads\\b"),
    QRegularExpression::CaseInsensitiveOption
  };
  if (quick_downloads_re.match (normalized).hasMatch ())
    {
      static QRegularExpression const hr_separator_re {
        QStringLiteral ("\\n[ \\t]*---+[ \\t]*\\n")
      };
      auto const hr_match = hr_separator_re.match (normalized);
      if (hr_match.hasMatch ())
        {
          auto const remainder = normalized.mid (hr_match.capturedEnd ()).trimmed ();
          if (!remainder.isEmpty ()) return remainder;
        }

      static QRegularExpression const next_h2_re {
        QStringLiteral ("\\n## (?!#)")
      };
      auto const h2_match = next_h2_re.match (normalized, 1);
      if (h2_match.hasMatch ())
        {
          auto const remainder = normalized.mid (h2_match.capturedStart () + 1).trimmed ();
          if (!remainder.isEmpty ()) return remainder;
        }
    }

  return normalized;
}

QString UpdateChecker::current_platform_os_key ()
{
#if defined(Q_OS_MACOS)
  return QStringLiteral ("macos");
#elif defined(Q_OS_WIN)
  return QStringLiteral ("windows");
#elif defined(Q_OS_LINUX)
  return QStringLiteral ("linux");
#else
  return QStringLiteral ("other");
#endif
}

QString UpdateChecker::current_platform_arch_key ()
{
  auto const arch = QSysInfo::currentCpuArchitecture ().trimmed ().toLower ();
  if (arch == QLatin1String ("arm64") || arch == QLatin1String ("aarch64"))
    {
      return QStringLiteral ("arm64");
    }
  if (arch == QLatin1String ("x86_64") || arch == QLatin1String ("amd64"))
    {
      return QStringLiteral ("x86_64");
    }
  return arch;
}

UpdateChecker::AssetMatch UpdateChecker::select_platform_download_asset (
  QJsonArray const& assets,
  QString const& os_key,
  QString const& arch_key)
{
  // Linux has multiple package formats (.deb, .rpm, .AppImage) and distro
  // baselines, so direct Linux users to the GitHub Release Quick Downloads page.
  if (os_key != QLatin1String ("macos") && os_key != QLatin1String ("windows"))
    {
      return {};
    }

  AssetMatch fallback_macos_dmg;
  static QRegularExpression const win_installer_re {QStringLiteral ("-win\\d+\\.exe$"),
                                                    QRegularExpression::CaseInsensitiveOption};

  for (auto const& item : assets)
    {
      if (!item.isObject ()) continue;
      auto const obj = item.toObject ();
      auto const name = obj.value (QStringLiteral ("name")).toString ();
      auto const url = https_release_link (obj.value (QStringLiteral ("browser_download_url")));
      if (name.isEmpty () || url.isEmpty ()) continue;

      if (os_key == QLatin1String ("macos"))
        {
          QString const expected_pkg_suffix = (arch_key == QLatin1String ("arm64"))
            ? QStringLiteral ("-arm64-macOS.pkg")
            : QStringLiteral ("-x86_64-macOS.pkg");
          if (name.endsWith (expected_pkg_suffix, Qt::CaseInsensitive))
            {
              return AssetMatch {name, url};
            }

          QString const expected_dmg_suffix = (arch_key == QLatin1String ("arm64"))
            ? QStringLiteral ("-arm64-macOS.dmg")
            : QStringLiteral ("-x86_64-macOS.dmg");
          if (fallback_macos_dmg.download_url.isEmpty ()
              && name.endsWith (expected_dmg_suffix, Qt::CaseInsensitive))
            {
              fallback_macos_dmg = AssetMatch {name, url};
            }
        }
      else if (os_key == QLatin1String ("windows"))
        {
          if (win_installer_re.match (name).hasMatch ())
            {
              return AssetMatch {name, url};
            }
        }
    }

  return fallback_macos_dmg;
}

std::optional<UpdateChecker::ReleaseInfo> UpdateChecker::select_best_release (
  QByteArray const& json_payload,
  SemanticVersion const& current_version,
  Channel channel,
  QString const& os_key,
  QString const& arch_key,
  QString * error_out)
{
  QJsonParseError parse_error;
  auto const doc = QJsonDocument::fromJson (json_payload, &parse_error);
  if (parse_error.error != QJsonParseError::NoError || (!doc.isArray () && !doc.isObject ()))
    {
      if (error_out)
        {
          *error_out = tr ("Received an invalid response while checking for updates.");
        }
      return std::nullopt;
    }

  QJsonArray releases;
  if (doc.isArray ())
    {
      releases = doc.array ();
    }
  else
    {
      releases.append (doc.object ());
    }

  std::optional<ReleaseInfo> best;
  for (auto const& entry : releases)
    {
      if (!entry.isObject ()) continue;
      auto const obj = entry.toObject ();
      if (obj.value (QStringLiteral ("draft")).toBool (false)) continue;

      auto const tag = obj.value (QStringLiteral ("tag_name")).toString ().trimmed ();
      auto const parsed = SemanticVersion::parse (tag);
      if (!parsed.valid) continue;

      bool const is_pre = obj.value (QStringLiteral ("prerelease")).toBool (false)
        || parsed.is_prerelease ();
      if (channel == Channel::Stable && is_pre) continue;

      if (current_version.valid && !(parsed > current_version)) continue;
      if (best.has_value () && !(parsed > best->version)) continue;

      ReleaseInfo candidate;
      candidate.tag_name = tag;
      candidate.version_string = parsed.normalized_string ();
      candidate.version = parsed;
      candidate.prerelease = is_pre;
      candidate.html_url = https_release_link (obj.value (QStringLiteral ("html_url")));
      candidate.release_notes = obj.value (QStringLiteral ("body")).toString ();
      candidate.published_at = obj.value (QStringLiteral ("published_at")).toString ().trimmed ();

      auto const asset = select_platform_download_asset (
        obj.value (QStringLiteral ("assets")).toArray (), os_key, arch_key);
      if (!asset.download_url.isEmpty ())
        {
          candidate.download_url = asset.download_url;
          candidate.download_asset_name = asset.name;
        }
      else
        {
          candidate.download_url = candidate.html_url;
        }

      best = std::move (candidate);
    }

  return best;
}
