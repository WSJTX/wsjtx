#ifndef WSJTX_UPDATE_CHECKER_HPP_
#define WSJTX_UPDATE_CHECKER_HPP_

#include <optional>

#include <QDateTime>
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

class UpdateChecker final
  : public QObject
{
  Q_OBJECT

public:
  enum class Channel
  {
    Stable,
    Beta,
  };
  Q_ENUM (Channel)

  struct SemanticVersion
  {
    enum class PrereleaseKind
    {
      Devel = 0,
      Alpha = 1,
      Beta = 2,
      Rc = 3,
      Other = 4,
      None = 5,
    };

    int major {0};
    int minor {0};
    int patch {0};
    PrereleaseKind prerelease_kind {PrereleaseKind::None};
    int prerelease_number {0};
    QString prerelease_tag;
    bool valid {false};

    bool is_prerelease () const {return prerelease_kind != PrereleaseKind::None;}
    bool is_devel () const {return valid && prerelease_kind == PrereleaseKind::Devel;}
    QString normalized_string () const;

    static SemanticVersion parse (QString const& version_or_tag);
    static SemanticVersion from_build_metadata (int major, int minor, int patch,
                                                QString const& release_channel,
                                                QString const& prerelease_number);
    static SemanticVersion current_build_version ();

    friend bool operator == (SemanticVersion const& lhs, SemanticVersion const& rhs);
    friend bool operator != (SemanticVersion const& lhs, SemanticVersion const& rhs) {return !(lhs == rhs);}
    friend bool operator < (SemanticVersion const& lhs, SemanticVersion const& rhs);
    friend bool operator > (SemanticVersion const& lhs, SemanticVersion const& rhs) {return rhs < lhs;}
    friend bool operator <= (SemanticVersion const& lhs, SemanticVersion const& rhs) {return !(rhs < lhs);}
    friend bool operator >= (SemanticVersion const& lhs, SemanticVersion const& rhs) {return !(lhs < rhs);}
  };

  struct ReleaseInfo
  {
    QString tag_name;
    QString version_string;
    SemanticVersion version;
    bool prerelease {false};
    QString html_url;
    QString download_url;
    QString download_asset_name;
    QString release_notes;
    QString published_at;
  };

  struct AssetMatch
  {
    QString name;
    QString download_url;
  };

  static constexpr qint64 check_interval_seconds {24 * 60 * 60};
  static constexpr int poll_timer_interval_ms {6 * 60 * 60 * 1000};
  static constexpr int request_timeout_ms {15 * 1000};

  // Pass nullptr to use an internal QNetworkAccessManager that rejects TLS
  // errors silently without showing modal certificate prompts.
  explicit UpdateChecker (QNetworkAccessManager * network_manager = nullptr,
                          QObject * parent = nullptr);
  ~UpdateChecker () override;

  void set_releases_url (QUrl const& url);
  QUrl releases_url () const {return releases_url_;}

  void set_latest_release_url (QUrl const& url);
  QUrl latest_release_url () const {return latest_release_url_;}
  QUrl endpoint_url_for_channel (Channel channel) const;

  void set_current_version (SemanticVersion const& version);
  SemanticVersion current_version () const {return current_version_;}

  void set_cached_etag (QString const& etag);
  QString cached_etag () const {return cached_etag_;}

  bool is_checking () const;

  void check_for_updates (Channel channel, bool manual);
  void abort ();

  static Channel default_channel_for_build (QString const& release_channel);
  static Channel default_channel_for_current_build ();
  static QString channel_to_key (Channel channel);
  static Channel channel_from_key (QString const& key, Channel fallback);

  static bool is_check_due (QDateTime const& last_check_utc, QDateTime const& now_utc);
  static QString format_release_notes_for_display (QString const& raw_notes);

  static QString current_platform_os_key ();
  static QString current_platform_arch_key ();
  static AssetMatch select_platform_download_asset (QJsonArray const& assets,
                                                    QString const& os_key,
                                                    QString const& arch_key);

  static std::optional<ReleaseInfo> select_best_release (QByteArray const& json_payload,
                                                         SemanticVersion const& current_version,
                                                         Channel channel,
                                                         QString const& os_key,
                                                         QString const& arch_key,
                                                         QString * error_out = nullptr);

  Q_SIGNAL void update_available (UpdateChecker::ReleaseInfo const& release, bool manual);
  Q_SIGNAL void no_update_available (bool manual, QString const& message);
  Q_SIGNAL void check_failed (QString const& reason, bool manual);
  Q_SIGNAL void check_completed_utc (QDateTime const& checked_at_utc, UpdateChecker::Channel channel);

private:
  void handle_reply_finished ();
  void handle_timeout ();
  bool process_payload (QByteArray const& payload, bool manual);

  QNetworkAccessManager * network_manager_;
  QUrl releases_url_;
  QUrl latest_release_url_;
  SemanticVersion current_version_;
  QUrl cached_url_;
  QString cached_etag_;
  QByteArray cached_payload_;
  QUrl active_url_;
  Channel active_channel_ {Channel::Stable};
  bool active_manual_ {false};
  bool active_uses_latest_endpoint_ {false};
  bool timed_out_ {false};
  QPointer<QNetworkReply> reply_;
  QTimer timeout_timer_;
};

#endif
