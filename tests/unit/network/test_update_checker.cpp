#include <QtTest/QtTest>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>

#include "Network/UpdateChecker.hpp"

Q_DECLARE_METATYPE(UpdateChecker::ReleaseInfo)

namespace
{
  template<typename Responder>
  void serve_requests (QTcpServer& server, Responder respond)
  {
    QObject::connect (&server, &QTcpServer::newConnection, &server, [&server, respond] {
      while (auto * socket = server.nextPendingConnection ())
        {
          QObject::connect (socket, &QTcpSocket::readyRead, socket,
                            [socket, respond, headers = QByteArray {}] () mutable {
            headers += socket->readAll ();
            if (!headers.contains ("\r\n\r\n")) return;
            QObject::disconnect (socket, &QTcpSocket::readyRead, socket, nullptr);
            socket->write (respond (headers));
            socket->disconnectFromHost ();
          });
          QObject::connect (socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
  }

  QByteArray sample_releases_json ()
  {
    QJsonArray assets_ga;
    assets_ga.append (QJsonObject {
      {"name", "wsjtx-3.4.0-win64.exe"},
      {"browser_download_url", "https://github.com/WSJTX/wsjtx/releases/download/v3.4.0/wsjtx-3.4.0-win64.exe"},
    });
    assets_ga.append (QJsonObject {
      {"name", "wsjtx-3.4.0-arm64-macOS.pkg"},
      {"browser_download_url", "https://github.com/WSJTX/wsjtx/releases/download/v3.4.0/wsjtx-3.4.0-arm64-macOS.pkg"},
    });
    assets_ga.append (QJsonObject {
      {"name", "wsjtx-3.4.0-x86_64-macOS.pkg"},
      {"browser_download_url", "https://github.com/WSJTX/wsjtx/releases/download/v3.4.0/wsjtx-3.4.0-x86_64-macOS.pkg"},
    });
    assets_ga.append (QJsonObject {
      {"name", "wsjtx-3.4.0-linux-x86_64.deb"},
      {"browser_download_url", "https://github.com/WSJTX/wsjtx/releases/download/v3.4.0/wsjtx-3.4.0-linux-x86_64.deb"},
    });

    QJsonArray releases;
    releases.append (QJsonObject {
      {"tag_name", "v3.5.0-rc1"},
      {"prerelease", true},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.5.0-rc1"},
      {"body", "Release candidate 1 notes"},
      {"published_at", "2026-11-28T12:00:00Z"},
      {"assets", QJsonArray {}},
    });
    releases.append (QJsonObject {
      {"tag_name", "v3.6.0"},
      {"prerelease", false},
      {"draft", true},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.6.0"},
      {"body", "Unpublished draft"},
      {"published_at", "2026-11-29T12:00:00Z"},
      {"assets", QJsonArray {}},
    });
    releases.append (QJsonObject {
      {"tag_name", "v3.4.0"},
      {"prerelease", false},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.4.0"},
      {"body", "Stable 3.4.0 release notes"},
      {"published_at", "2026-11-20T12:00:00Z"},
      {"assets", assets_ga},
    });

    return QJsonDocument {releases}.toJson (QJsonDocument::Compact);
  }
}

class TestUpdateChecker final
  : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase ()
  {
    qRegisterMetaType<UpdateChecker::ReleaseInfo> ("UpdateChecker::ReleaseInfo");
    qRegisterMetaType<UpdateChecker::Channel> ("UpdateChecker::Channel");
  }

  void version_parsing_and_ordering ()
  {
    auto const devel = UpdateChecker::SemanticVersion::from_build_metadata (3, 3, 0, "DEVEL", "");
    auto const parsed_devel = UpdateChecker::SemanticVersion::parse ("3.3.0-devel");
    auto const alpha1 = UpdateChecker::SemanticVersion::parse ("v3.3.0-alpha1");
    auto const beta1 = UpdateChecker::SemanticVersion::parse ("v3.3.0-beta1");
    auto const beta2 = UpdateChecker::SemanticVersion::parse ("3.3.0-beta2");
    auto const rc1 = UpdateChecker::SemanticVersion::parse ("v3.3.0-rc1");
    auto const rc2 = UpdateChecker::SemanticVersion::parse ("v3.3.0-rc.2");
    auto const ga = UpdateChecker::SemanticVersion::parse ("v3.3.0");
    auto const next_beta = UpdateChecker::SemanticVersion::parse ("v3.3.1-beta1");
    auto const next_ga = UpdateChecker::SemanticVersion::parse ("3.3.1");

    QVERIFY (devel.valid);
    QVERIFY (parsed_devel.valid);
    QVERIFY (alpha1.valid);
    QVERIFY (beta1.valid);
    QVERIFY (beta2.valid);
    QVERIFY (rc1.valid);
    QVERIFY (rc2.valid);
    QVERIFY (ga.valid);
    QVERIFY (next_beta.valid);
    QVERIFY (next_ga.valid);

    QCOMPARE (devel, parsed_devel);
    QCOMPARE (devel.normalized_string (), QStringLiteral ("3.3.0-devel"));
    QVERIFY (devel.is_devel ());
    QVERIFY (parsed_devel.is_devel ());
    QVERIFY (!alpha1.is_devel ());
    QVERIFY (!beta1.is_devel ());
    QVERIFY (!rc1.is_devel ());
    QVERIFY (!ga.is_devel ());
    QVERIFY (!UpdateChecker::SemanticVersion {}.is_devel ());
    QVERIFY (devel < alpha1);
    QVERIFY (alpha1 < beta1);
    QVERIFY (beta1 < beta2);
    QVERIFY (beta2 < rc1);
    QVERIFY (rc1 < rc2);
    QVERIFY (rc2 < ga);
    QVERIFY (ga < next_beta);
    QVERIFY (next_beta < next_ga);

    QCOMPARE (ga.normalized_string (), QStringLiteral ("3.3.0"));
    QCOMPARE (rc2.normalized_string (), QStringLiteral ("3.3.0-rc2"));
    QCOMPARE (beta1.normalized_string (), QStringLiteral ("3.3.0-beta1"));
    QVERIFY (!UpdateChecker::SemanticVersion::parse ("not-a-version").valid);
  }

  void format_release_notes_puts_changes_first ()
  {
    QString const with_hr = QStringLiteral (
      "## Quick Downloads\n\n"
      "Choose the installer for your platform.\n\n"
      "### macOS\n- Apple Silicon: [pkg](https://example.invalid/a.pkg)\n\n"
      "---\n\n"
      "## What's Changed\n- Fixed FT8 decoder issue\n- Improved accessibility\n");
    QCOMPARE (UpdateChecker::format_release_notes_for_display (with_hr),
              QStringLiteral ("## What's Changed\n- Fixed FT8 decoder issue\n- Improved accessibility"));

    QString const with_h2_only = QStringLiteral (
      "## Quick Downloads\r\n\r\n"
      "### Windows\r\n- 64-bit: [exe](https://example.invalid/a.exe)\r\n\r\n"
      "## Changes\r\n- Added JTTY improvements\r\n");
    QCOMPARE (UpdateChecker::format_release_notes_for_display (with_h2_only),
              QStringLiteral ("## Changes\n- Added JTTY improvements"));

    QString const plain_notes = QStringLiteral ("## Release Notes\n- Minor bug fixes");
    QCOMPARE (UpdateChecker::format_release_notes_for_display (plain_notes), plain_notes);

    QString const quick_downloads_only = QStringLiteral ("## Quick Downloads\n\n- Only links");
    QCOMPARE (UpdateChecker::format_release_notes_for_display (quick_downloads_only),
              quick_downloads_only);
  }

  void default_channel_follows_build_channel ()
  {
    QCOMPARE (UpdateChecker::default_channel_for_build ("GA"), UpdateChecker::Channel::Stable);
    QCOMPARE (UpdateChecker::default_channel_for_build ("BETA"), UpdateChecker::Channel::Beta);
    QCOMPARE (UpdateChecker::default_channel_for_build ("RC"), UpdateChecker::Channel::Beta);
    QCOMPARE (UpdateChecker::default_channel_for_build ("DEVEL"), UpdateChecker::Channel::Beta);
    QCOMPARE (UpdateChecker::default_channel_for_build (""), UpdateChecker::Channel::Stable);
  }

  void schedule_interval_is_24_hours ()
  {
    auto const now = QDateTime::fromString ("2026-11-29T12:00:00Z", Qt::ISODate);
    QVERIFY (UpdateChecker::is_check_due (QDateTime {}, now));
    QVERIFY (UpdateChecker::is_check_due (now.addDays (90), now));
    QVERIFY (!UpdateChecker::is_check_due (now.addSecs (-23 * 3600), now));
    QVERIFY (UpdateChecker::is_check_due (now.addSecs (-24 * 3600), now));
    QVERIFY (UpdateChecker::is_check_due (now.addSecs (-36 * 3600), now));
  }

  void select_best_release_respects_channel_and_platform ()
  {
    auto const payload = sample_releases_json ();
    auto const current = UpdateChecker::SemanticVersion::parse ("3.3.0");

    QString error;
    auto const stable_mac = UpdateChecker::select_best_release (
      payload, current, UpdateChecker::Channel::Stable, "macos", "arm64", &error);
    QVERIFY (error.isEmpty ());
    QVERIFY (stable_mac.has_value ());
    QCOMPARE (stable_mac->version_string, QStringLiteral ("3.4.0"));
    QCOMPARE (stable_mac->download_asset_name, QStringLiteral ("wsjtx-3.4.0-arm64-macOS.pkg"));
    QVERIFY (stable_mac->download_url.endsWith ("wsjtx-3.4.0-arm64-macOS.pkg"));

    auto const stable_win = UpdateChecker::select_best_release (
      payload, current, UpdateChecker::Channel::Stable, "windows", "x86_64", &error);
    QVERIFY (stable_win.has_value ());
    QCOMPARE (stable_win->download_asset_name, QStringLiteral ("wsjtx-3.4.0-win64.exe"));

    auto const stable_linux = UpdateChecker::select_best_release (
      payload, current, UpdateChecker::Channel::Stable, "linux", "x86_64", &error);
    QVERIFY (stable_linux.has_value ());
    QVERIFY (stable_linux->download_asset_name.isEmpty ());
    QCOMPARE (stable_linux->download_url, stable_linux->html_url);

    auto const beta_release = UpdateChecker::select_best_release (
      payload, current, UpdateChecker::Channel::Beta, "macos", "arm64", &error);
    QVERIFY (beta_release.has_value ());
    QCOMPARE (beta_release->version_string, QStringLiteral ("3.5.0-rc1"));
    QVERIFY (beta_release->prerelease);

    // Beta user on 3.4.0-rc2 is promoted to 3.4.0 GA when no newer beta exists.
    auto const rc_current = UpdateChecker::SemanticVersion::parse ("3.4.0-rc2");
    QJsonArray ga_only;
    ga_only.append (QJsonObject {
      {"tag_name", "v3.4.0"},
      {"prerelease", false},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.4.0"},
      {"body", "Final release"},
      {"assets", QJsonArray {}},
    });
    auto const promoted = UpdateChecker::select_best_release (
      QJsonDocument {ga_only}.toJson (QJsonDocument::Compact),
      rc_current,
      UpdateChecker::Channel::Beta,
      "linux",
      "x86_64",
      &error);
    QVERIFY (promoted.has_value ());
    QCOMPARE (promoted->version_string, QStringLiteral ("3.4.0"));

    // Already up to date.
    auto const latest_current = UpdateChecker::SemanticVersion::parse ("3.5.0-rc1");
    auto const none = UpdateChecker::select_best_release (
      payload, latest_current, UpdateChecker::Channel::Beta, "macos", "arm64", &error);
    QVERIFY (error.isEmpty ());
    QVERIFY (!none.has_value ());

    // Single JSON object (from /releases/latest) is accepted.
    QJsonObject single_ga {
      {"tag_name", "v3.4.1"},
      {"prerelease", false},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.4.1"},
      {"body", "Patch release"},
      {"assets", QJsonArray {}},
    };
    auto const latest_single = UpdateChecker::select_best_release (
      QJsonDocument {single_ga}.toJson (QJsonDocument::Compact),
      current,
      UpdateChecker::Channel::Stable,
      "linux",
      "x86_64",
      &error);
    QVERIFY (error.isEmpty ());
    QVERIFY (latest_single.has_value ());
    QCOMPARE (latest_single->version_string, QStringLiteral ("3.4.1"));

    // Invalid JSON reports error.
    auto const bad = UpdateChecker::select_best_release (
      "{not json", current, UpdateChecker::Channel::Stable, "macos", "arm64", &error);
    QVERIFY (!bad.has_value ());
    QVERIFY (!error.isEmpty ());
  }

  void release_links_require_https_data ()
  {
    QTest::addColumn<QString> ("asset");
    QTest::addColumn<QString> ("page");
    QTest::addColumn<QString> ("expected_asset");
    QTest::addColumn<QString> ("expected_page");

    QString const installer {"https://downloads.example.org/wsjtx-win64.exe"};
    QString const release {"https://github.com/WSJTX/wsjtx/releases/tag/v3.4.0"};
    QTest::newRow ("https on distinct hosts") << installer << release << installer << release;
    QTest::newRow ("http installer") << QString {"http://downloads.example.org/app.exe"} << release << QString {} << release;
    QTest::newRow ("relative installer") << QString {"/wsjtx.exe"} << release << QString {} << release;
    QTest::newRow ("hostless https installer") << QString {"https:///wsjtx.exe"} << release << QString {} << release;
    QTest::newRow ("malformed installer") << QString {"https://example.org/%zz"} << release << QString {} << release;
    QTest::newRow ("local release page") << installer << QString {"file:///release.html"} << installer << QString {};
    QTest::newRow ("neither usable") << QString {"file:///wsjtx.exe"} << QString {"//example.org/release"} << QString {} << QString {};
  }

  void release_links_require_https ()
  {
    QFETCH (QString, asset);
    QFETCH (QString, page);
    QFETCH (QString, expected_asset);
    QFETCH (QString, expected_page);

    QString const name {"wsjtx-3.4.0-win64.exe"};
    QJsonObject release {
      {"tag_name", "v3.4.0"}, {"html_url", page},
      {"assets", QJsonArray {QJsonObject {{"name", name}, {"browser_download_url", asset}}}}
    };
    auto const best = UpdateChecker::select_best_release (
      QJsonDocument {release}.toJson (), UpdateChecker::SemanticVersion::parse ("3.0.2"),
      UpdateChecker::Channel::Stable, "windows", "x86_64");
    QVERIFY (best.has_value ());
    QCOMPARE (best->html_url, expected_page);
    QCOMPARE (best->download_url, expected_asset.isEmpty () ? expected_page : expected_asset);
    QCOMPARE (best->download_asset_name, expected_asset.isEmpty () ? QString {} : name);
  }

  void http_etag_and_rate_limit_handling ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));

    QNetworkAccessManager nam;
    UpdateChecker checker {&nam};
    int request_count = 0;
    QByteArray seen_if_none_match;
    QStringList seen_paths;
    auto const body = sample_releases_json ();

    serve_requests (server, [&] (QByteArray const& req) {
      ++request_count;
      seen_if_none_match.clear ();
      auto const lines = req.split ('\n');
      if (!lines.isEmpty ())
        {
          auto const parts = lines.first ().trimmed ().split (' ');
          if (parts.size () >= 2)
            {
              seen_paths << QString::fromLatin1 (parts.at (1));
            }
        }
      for (auto const& line : lines)
        {
          if (line.toLower ().startsWith ("if-none-match:"))
            {
              seen_if_none_match = line.mid (14).trimmed ();
            }
        }

      QByteArray response;
      if (request_count == 1)
        {
          // The background request reached the server and its reply is still pending.
          checker.check_for_updates (UpdateChecker::Channel::Beta, true);
          response = "HTTP/1.1 200 OK\r\n"
                     "Content-Type: application/json\r\n"
                     "ETag: \"abc123\"\r\n"
                     "Content-Length: " + QByteArray::number (body.size ()) + "\r\n"
                     "Connection: close\r\n\r\n" + body;
        }
      else if (request_count == 2)
        {
          response = "HTTP/1.1 304 Not Modified\r\n"
                     "ETag: \"abc123\"\r\n"
                     "Connection: close\r\n\r\n";
        }
      else
        {
          response = "HTTP/1.1 403 Forbidden\r\n"
                     "Content-Length: 0\r\n"
                     "Connection: close\r\n\r\n";
        }
      return response;
    });

    checker.set_current_version (UpdateChecker::SemanticVersion::parse ("3.3.0"));
    checker.set_releases_url (QUrl {QStringLiteral ("http://127.0.0.1:%1/releases?per_page=20").arg (server.serverPort ())});

    QSignalSpy avail_spy {&checker, &UpdateChecker::update_available};
    QSignalSpy completed_spy {&checker, &UpdateChecker::check_completed_utc};
    QSignalSpy failed_spy {&checker, &UpdateChecker::check_failed};

    checker.check_for_updates (UpdateChecker::Channel::Beta, false);
    QTRY_COMPARE_WITH_TIMEOUT (avail_spy.count (), 1, 5000);
    QCOMPARE (completed_spy.count (), 1);
    QCOMPARE (completed_spy.last ().at (1).value<UpdateChecker::Channel> (), UpdateChecker::Channel::Beta);
    QCOMPARE (request_count, 1);
    QVERIFY (avail_spy.last ().at (1).toBool ());
    QCOMPARE (checker.cached_etag (), QStringLiteral ("\"abc123\""));
    QCOMPARE (seen_paths.last (), QStringLiteral ("/releases?per_page=20"));

    // Request 2: 304 Not Modified sends If-None-Match and re-evaluates cached payload
    checker.check_for_updates (UpdateChecker::Channel::Beta, false);
    QTRY_COMPARE_WITH_TIMEOUT (avail_spy.count (), 2, 5000);
    QCOMPARE (seen_if_none_match, QByteArray ("\"abc123\""));

    // Request 3: 403 Forbidden -> rate limit error
    checker.check_for_updates (UpdateChecker::Channel::Beta, true);
    QTRY_COMPARE_WITH_TIMEOUT (failed_spy.count (), 1, 5000);
    QVERIFY (failed_spy.at (0).at (0).toString ().contains ("rate limit", Qt::CaseInsensitive));
    QCOMPARE (failed_spy.at (0).at (1).toBool (), true);
  }

  void http_fresh_checker_with_etag_fetches_full_payload ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));

    bool saw_if_none_match = false;
    auto const body = sample_releases_json ();

    serve_requests (server, [&] (QByteArray const& req) {
      if (req.toLower ().contains ("if-none-match:"))
        {
          saw_if_none_match = true;
        }
      QByteArray const response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json\r\n"
        "ETag: \"fresh-etag\"\r\n"
        "Content-Length: " + QByteArray::number (body.size ()) + "\r\n"
        "Connection: close\r\n\r\n" + body;
      return response;
    });

    // Also verifies default dedicated internal QNetworkAccessManager (nullptr).
    UpdateChecker checker {nullptr};
    checker.set_current_version (UpdateChecker::SemanticVersion::parse ("3.3.0"));
    checker.set_releases_url (QUrl {QStringLiteral ("http://127.0.0.1:%1/releases?per_page=20").arg (server.serverPort ())});
    checker.set_cached_etag (QStringLiteral ("\"stale-persisted-etag\""));

    QSignalSpy avail_spy {&checker, &UpdateChecker::update_available};
    QSignalSpy no_update_spy {&checker, &UpdateChecker::no_update_available};

    checker.check_for_updates (UpdateChecker::Channel::Beta, false);
    QTRY_COMPARE_WITH_TIMEOUT (avail_spy.count (), 1, 5000);
    QCOMPARE (no_update_spy.count (), 0);
    QVERIFY (!saw_if_none_match);
  }

  void http_stable_uses_latest_endpoint_and_handles_404 ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));

    int request_count = 0;
    QStringList seen_paths;
    QByteArray const single_ga = QJsonDocument {QJsonObject {
      {"tag_name", "v3.4.0"},
      {"prerelease", false},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.4.0"},
      {"body", "GA notes"},
      {"assets", QJsonArray {}},
    }}.toJson (QJsonDocument::Compact);

    serve_requests (server, [&] (QByteArray const& req) {
      ++request_count;
      auto const parts = req.split ('\n').first ().trimmed ().split (' ');
      if (parts.size () >= 2) seen_paths << QString::fromLatin1 (parts.at (1));

      QByteArray response;
      if (request_count <= 2)
        {
          response = "HTTP/1.1 200 OK\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: " + QByteArray::number (single_ga.size ()) + "\r\n"
                     "Connection: close\r\n\r\n" + single_ga;
        }
      else
        {
          response = "HTTP/1.1 404 Not Found\r\n"
                     "Content-Length: 0\r\n"
                     "Connection: close\r\n\r\n";
        }
      return response;
    });

    UpdateChecker checker {nullptr};
    checker.set_current_version (UpdateChecker::SemanticVersion::parse ("3.3.0"));
    checker.set_releases_url (QUrl {QStringLiteral ("http://127.0.0.1:%1/releases?per_page=20").arg (server.serverPort ())});

    QSignalSpy avail_spy {&checker, &UpdateChecker::update_available};
    QSignalSpy no_update_spy {&checker, &UpdateChecker::no_update_available};
    QSignalSpy failed_spy {&checker, &UpdateChecker::check_failed};

    // Request 1: Stable queries /releases/latest and parses single JSON object
    checker.check_for_updates (UpdateChecker::Channel::Stable, false);
    QTRY_COMPARE_WITH_TIMEOUT (avail_spy.count (), 1, 5000);
    QCOMPARE (seen_paths.at (0), QStringLiteral ("/releases/latest"));

    checker.set_current_version (UpdateChecker::SemanticVersion::parse ("3.5.0-devel"));
    checker.check_for_updates (UpdateChecker::Channel::Stable, true);
    QTRY_COMPARE_WITH_TIMEOUT (no_update_spy.count (), 1, 5000);
    QCOMPARE (no_update_spy.last ().at (1).toString (), QStringLiteral ("No newer stable release is available."));

    checker.check_for_updates (UpdateChecker::Channel::Stable, true);
    QTRY_COMPARE_WITH_TIMEOUT (no_update_spy.count (), 2, 5000);
    QVERIFY (no_update_spy.last ().at (0).toBool ());
    QCOMPARE (no_update_spy.last ().at (1).toString (), QStringLiteral ("Couldn't find a stable release on GitHub."));
    QCOMPARE (failed_spy.count (), 0);
  }

  void http_invalid_json_does_not_commit_etag_or_completion ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));

    serve_requests (server, [] (QByteArray const&) {
      QByteArray const bad_body = "{not-valid-json";
      QByteArray const response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json\r\n"
        "ETag: \"bad-payload-etag\"\r\n"
        "Content-Length: " + QByteArray::number (bad_body.size ()) + "\r\n"
        "Connection: close\r\n\r\n" + bad_body;
      return response;
    });

    UpdateChecker checker {nullptr};
    checker.set_current_version (UpdateChecker::SemanticVersion::parse ("3.3.0"));
    checker.set_releases_url (QUrl {QStringLiteral ("http://127.0.0.1:%1/releases?per_page=20").arg (server.serverPort ())});

    QSignalSpy failed_spy {&checker, &UpdateChecker::check_failed};
    QSignalSpy completed_spy {&checker, &UpdateChecker::check_completed_utc};

    checker.check_for_updates (UpdateChecker::Channel::Beta, true);
    QTRY_COMPARE_WITH_TIMEOUT (failed_spy.count (), 1, 5000);
    QCOMPARE (completed_spy.count (), 0);
    QVERIFY (checker.cached_etag ().isEmpty ());
  }

  void devel_skips_automatic_checks_but_allows_manual ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));

    int request_count = 0;
    QByteArray const beta_body = QJsonDocument {QJsonArray {QJsonObject {
      {"tag_name", "v3.3.0-beta11"},
      {"prerelease", true},
      {"draft", false},
      {"html_url", "https://github.com/WSJTX/wsjtx/releases/tag/v3.3.0-beta11"},
      {"body", "Beta 11 notes"},
      {"assets", QJsonArray {}},
    }}}.toJson (QJsonDocument::Compact);

    serve_requests (server, [&] (QByteArray const&) {
      ++request_count;
      QByteArray const response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number (beta_body.size ()) + "\r\n"
        "Connection: close\r\n\r\n" + beta_body;
      return response;
    });

    UpdateChecker checker {nullptr};
    checker.set_current_version (
      UpdateChecker::SemanticVersion::from_build_metadata (3, 3, 0, "DEVEL", ""));
    checker.set_releases_url (
      QUrl {QStringLiteral ("http://127.0.0.1:%1/releases?per_page=20").arg (server.serverPort ())});

    QSignalSpy avail_spy {&checker, &UpdateChecker::update_available};
    QSignalSpy no_update_spy {&checker, &UpdateChecker::no_update_available};
    QSignalSpy failed_spy {&checker, &UpdateChecker::check_failed};
    QSignalSpy completed_spy {&checker, &UpdateChecker::check_completed_utc};

    checker.check_for_updates (UpdateChecker::Channel::Beta, false);
    QVERIFY (!checker.is_checking ());
    checker.check_for_updates (UpdateChecker::Channel::Stable, false);
    QVERIFY (!checker.is_checking ());
    QTest::qWait (50);
    QCOMPARE (request_count, 0);
    QCOMPARE (avail_spy.count (), 0);
    QCOMPARE (no_update_spy.count (), 0);
    QCOMPARE (failed_spy.count (), 0);
    QCOMPARE (completed_spy.count (), 0);

    checker.check_for_updates (UpdateChecker::Channel::Beta, true);
    QTRY_COMPARE_WITH_TIMEOUT (avail_spy.count (), 1, 5000);
    QCOMPARE (request_count, 1);
    QCOMPARE (avail_spy.last ().at (0).value<UpdateChecker::ReleaseInfo> ().version_string,
              QStringLiteral ("3.3.0-beta11"));
    QVERIFY (avail_spy.last ().at (1).toBool ());
  }
};

QTEST_MAIN (TestUpdateChecker)
#include "test_update_checker.moc"
