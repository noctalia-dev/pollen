#include "calendar/google_accounts.h"

#include "core/log.h"
#include "i18n/i18n.h"
#include "net/url_open.h"
#include "notification/notification_manager.h"

namespace {

  constexpr Logger kLog("calendar");
  constexpr auto kConnectPollInterval = std::chrono::seconds{2};

} // namespace

namespace calendar {

  GoogleAccounts::GoogleAccounts(
      HttpClient& httpClient, CalendarCredentialStore& credentials, NotificationManager* notifications, Hooks hooks
  )
      : m_oauth(httpClient), m_google(httpClient), m_credentials(credentials), m_notifications(notifications),
        m_hooks(std::move(hooks)) {}

  std::optional<std::chrono::steady_clock::time_point> GoogleAccounts::nextConnectPollAt() const {
    if (m_connect.state == ConnectState::Pending && !m_connect.inFlight) {
      return m_connect.nextPollAt;
    }
    return std::nullopt;
  }

  void GoogleAccounts::tick(std::chrono::steady_clock::time_point now) {
    if (m_connect.state != ConnectState::Pending || m_connect.inFlight || now < m_connect.nextPollAt) {
      return;
    }
    if (now >= m_connect.deadline) {
      kLog.warn("google connect timed out for account {}", m_connect.accountId);
      notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-timeout"));
      wipeString(m_connect.pollToken);
      m_connect.state = ConnectState::Failed;
      m_hooks.changed();
    } else {
      pollConnect();
    }
  }

  void GoogleAccounts::retainSessions(const std::unordered_set<std::string>& accountIds) {
    if (!m_connect.accountId.empty() && !accountIds.contains(m_connect.accountId)) {
      wipeString(m_connect.pollToken);
      m_connect = ConnectFlow{.generation = m_connect.generation + 1};
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end();) {
      if (accountIds.contains(it->first)) {
        ++it;
        continue;
      }
      wipeString(it->second.accessToken);
      it = m_sessions.erase(it);
    }
  }

  void GoogleAccounts::notifyConnectFailure(const std::string& body) const {
    if (m_notifications == nullptr) {
      kLog.warn("google connect failure notification dropped: notification manager unavailable");
      return;
    }
    m_notifications->addInternal(
        i18n::tr("notifications.internal.calendar"),
        i18n::tr("notifications.internal.calendar-google-connect-failed-title"), body, Urgency::Critical,
        kDefaultNotificationTimeout * 2, std::string("pollen-glyph:calendar-x")
    );
  }

  void GoogleAccounts::notifyCredentialLocked() const {
    if (m_notifications == nullptr) {
      kLog.warn("locked calendar credential notification dropped: notification manager unavailable");
      return;
    }
    m_notifications->addInternal(
        i18n::tr("notifications.internal.calendar"),
        i18n::tr("notifications.internal.calendar-credential-locked-title"),
        i18n::tr("notifications.internal.calendar-credential-locked-body"), Urgency::Normal,
        kDefaultNotificationTimeout * 2, std::string("pollen-glyph:key")
    );
  }

  void GoogleAccounts::refreshToken(const std::string& accountId, std::function<void(SyncFailure, std::string)> cb) {
    m_credentials.lookup(
        CredentialKind::RefreshToken, accountId,
        [this, accountId, cb = std::move(cb)](
            security::SecretStoreStatus status, const CalendarCredentialStore::Secret& storedRefreshToken
        ) mutable {
          if (!m_hooks.refreshCurrent()) {
            cb(SyncFailure::Cancelled, {});
            return;
          }
          if (status == security::SecretStoreStatus::DeniedOrLocked) {
            if (!m_lockedNotificationShown) {
              m_lockedNotificationShown = true;
              notifyCredentialLocked();
            }
          } else if (!m_credentials.anyRefreshTokenLocked()) {
            m_lockedNotificationShown = false;
          }
          if (status != security::SecretStoreStatus::Success) {
            switch (status) {
            case security::SecretStoreStatus::NotFound:
              kLog.warn("google account {} has no stored refresh token; reconnect required", accountId);
              break;
            case security::SecretStoreStatus::Unavailable:
              kLog.warn(
                  "google account {} refresh token is unavailable because Secret Service is unavailable", accountId
              );
              break;
            case security::SecretStoreStatus::Cancelled:
              kLog.debug("google account {} refresh token lookup was cancelled", accountId);
              break;
            case security::SecretStoreStatus::DeniedOrLocked:
              kLog.warn("google account {} refresh token is locked or access was denied", accountId);
              break;
            case security::SecretStoreStatus::BackendError:
              kLog.warn("google account {} refresh token lookup failed", accountId);
              break;
            case security::SecretStoreStatus::Success:
              break;
            }
            cb(credentialFailure(status, CalendarCredentialSource::SecretService), {});
            return;
          }
          if (!storedRefreshToken || storedRefreshToken->empty()) {
            kLog.warn("google account {} has an empty refresh token; reconnect required", accountId);
            m_credentials.erase(
                CredentialKind::RefreshToken, accountId,
                [cb = std::move(cb)](security::SecretStoreStatus) { cb(SyncFailure::Credentials, {}); }
            );
            return;
          }
          std::string refreshToken = secretString(storedRefreshToken);
          m_oauth.refresh(
              refreshToken,
              [this, accountId, cb = std::move(cb)](bool ok, bool invalidGrant, OAuthTokens tokens) mutable {
                if (!m_hooks.refreshCurrent()) {
                  cb(SyncFailure::Cancelled, {});
                  return;
                }
                if (invalidGrant) {
                  kLog.warn("google account {} refresh token rejected; reconnect required", accountId);
                  clearSession(accountId);
                  // Keep the sync phase active until the keyring write has finished.
                  m_credentials.erase(
                      CredentialKind::RefreshToken, accountId,
                      [cb = std::move(cb)](security::SecretStoreStatus) { cb(SyncFailure::Authentication, {}); }
                  );
                  return;
                }
                if (!ok) {
                  cb(SyncFailure::Network, {});
                  return;
                }
                storeTokens(
                    accountId, std::move(tokens),
                    [this, accountId, cb = std::move(cb)](security::SecretStoreStatus storeStatus) mutable {
                      if (storeStatus != security::SecretStoreStatus::Success) {
                        clearSession(accountId);
                        cb(credentialFailure(storeStatus, CalendarCredentialSource::SecretService), {});
                        return;
                      }
                      cb(SyncFailure::None, m_sessions[accountId].accessToken);
                    }
                );
              }
          );
          wipeString(refreshToken);
        }
    );
  }

  void GoogleAccounts::fetchWithToken(
      const std::string& accountId, const std::vector<std::string>& selectedCalendars, const std::string& accessToken,
      bool allowRefreshRetry
  ) {
    m_hooks.downloading(accountId);
    m_google.fetchEvents(
        accessToken, selectedCalendars, m_windowStart, m_windowEnd,
        [this, accountId, selectedCalendars, allowRefreshRetry](
            SyncFailure failure, const std::vector<CalendarSource>& sources, std::vector<CalendarEvent> events
        ) {
          if (!m_hooks.refreshCurrent()) {
            m_hooks.accountDone(accountId, SyncFailure::Cancelled, {});
            return;
          }
          if (failure == SyncFailure::Authentication && allowRefreshRetry) {
            refreshToken(
                accountId,
                [this, accountId, selectedCalendars](SyncFailure refreshFailure, const std::string& newToken) {
                  if (refreshFailure != SyncFailure::None) {
                    m_hooks.accountDone(accountId, refreshFailure, {});
                  } else {
                    fetchWithToken(accountId, selectedCalendars, newToken, false);
                  }
                }
            );
            return;
          }
          if (failure == SyncFailure::None) {
            m_hooks.sourcesDiscovered(accountId, sources);
          }
          m_hooks.accountDone(accountId, failure, std::move(events));
        }
    );
  }

  void GoogleAccounts::fetch(
      const CalendarConfig::Account& account, std::chrono::system_clock::time_point windowStart,
      std::chrono::system_clock::time_point windowEnd
  ) {
    m_windowStart = windowStart;
    m_windowEnd = windowEnd;
    const std::string id = account.id;
    const std::vector<std::string> selectedCalendars = account.calendars;
    const auto session = m_sessions.find(id);
    const bool valid = session != m_sessions.end()
        && !session->second.accessToken.empty()
        && session->second.expiry > std::chrono::system_clock::now() + std::chrono::seconds{60};
    if (valid) {
      fetchWithToken(id, selectedCalendars, session->second.accessToken, true);
    } else {
      refreshToken(id, [this, id, selectedCalendars](SyncFailure failure, const std::string& token) {
        if (failure != SyncFailure::None) {
          m_hooks.accountDone(id, failure, {});
        } else {
          fetchWithToken(id, selectedCalendars, token, false);
        }
      });
    }
  }

  void GoogleAccounts::connect(const std::string& accountId, bool configured, const std::string& activationToken) {
    if (!configured) {
      kLog.warn("connectGoogleAccount: no google account with id {}", accountId);
      notifyConnectFailure(
          i18n::tr("notifications.internal.calendar-google-connect-missing-account", "account", accountId)
      );
      return;
    }

    m_connect.state = ConnectState::Pending;
    const std::uint64_t generation = ++m_connect.generation;
    m_connect.accountId = accountId;
    m_connect.inFlight = true;
    wipeString(m_connect.pollToken);
    m_hooks.changed();

    m_oauth.start([this, accountId, activationToken, generation](bool ok, GoogleOAuthBroker::StartResult result) {
      if (m_connect.generation != generation) {
        return;
      }
      m_connect.inFlight = false;
      if (!ok || result.pollToken.empty()) {
        kLog.warn("google oauth start failed for account {}", accountId);
        if (result.httpStatus == 429) {
          notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-rate-limited"));
        } else if (result.httpStatus > 0) {
          notifyConnectFailure(
              i18n::tr("notifications.internal.calendar-google-connect-start-http", "status", result.httpStatus)
          );
        } else {
          notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-start-failed"));
        }
        m_connect.state = ConnectState::Failed;
        m_hooks.changed();
        return;
      }
      m_connect.pollToken = std::move(result.pollToken);
      const int expiresIn = result.expiresIn > 0 ? result.expiresIn : 600;
      m_connect.deadline = std::chrono::steady_clock::now() + std::chrono::seconds{expiresIn};
      m_connect.nextPollAt = std::chrono::steady_clock::now() + kConnectPollInterval;
      const std::weak_ptr<void> lifetime = m_lifetime;
      const auto browserFailed = [this, lifetime, generation] {
        if (lifetime.expired()
            || generation != m_connect.generation
            || m_connect.state != ConnectState::Pending
            || m_connect.pollToken.empty()) {
          return;
        }
        ++m_connect.generation;
        m_connect.inFlight = false;
        wipeString(m_connect.pollToken);
        m_connect.state = ConnectState::Failed;
        notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-browser-failed"));
        m_hooks.changed();
      };
      if (!net::openInBrowser(result.authUrl, activationToken, browserFailed)) {
        browserFailed();
        return;
      }
      m_hooks.changed();
    });
  }

  void GoogleAccounts::pollConnect() {
    m_connect.inFlight = true;
    const std::string accountId = m_connect.accountId;
    const std::uint64_t generation = m_connect.generation;
    m_oauth.poll(
        m_connect.pollToken, [this, accountId, generation](GoogleOAuthBroker::PollStatus status, OAuthTokens tokens) {
          if (m_connect.generation != generation) {
            return;
          }
          m_connect.inFlight = false;
          if (m_connect.accountId != accountId) {
            return; // a newer flow superseded this one
          }
          using PollStatus = GoogleOAuthBroker::PollStatus;
          if (status != PollStatus::Pending) {
            wipeString(m_connect.pollToken);
          }
          switch (status) {
          case PollStatus::Pending:
            m_connect.nextPollAt = std::chrono::steady_clock::now() + kConnectPollInterval;
            break;
          case PollStatus::Complete:
            if (tokens.refreshToken.empty()) {
              notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-result-failed"));
              m_connect.state = ConnectState::Failed;
              m_hooks.changed();
              break;
            }
            m_connect.inFlight = true;
            storeTokens(
                accountId, std::move(tokens),
                [this, accountId, generation](security::SecretStoreStatus storeStatus) {
                  if (m_connect.generation != generation) {
                    return;
                  }
                  m_connect.inFlight = false;
                  if (m_connect.accountId != accountId) {
                    return;
                  }
                  if (storeStatus != security::SecretStoreStatus::Success) {
                    clearSession(accountId);
                    notifyConnectFailure(
                        i18n::tr("notifications.internal.calendar-google-connect-credential-store-failed")
                    );
                    m_connect.state = ConnectState::Failed;
                    m_hooks.changed();
                    return;
                  }
                  m_connect.state = ConnectState::Success;
                  m_hooks.authorized();
                  m_hooks.changed();
                },
                generation
            );
            break;
          case PollStatus::Expired:
            notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-expired"));
            m_connect.state = ConnectState::Failed;
            m_hooks.changed();
            break;
          case PollStatus::Error:
            notifyConnectFailure(i18n::tr("notifications.internal.calendar-google-connect-result-failed"));
            m_connect.state = ConnectState::Failed;
            m_hooks.changed();
            break;
          }
        }
    );
  }

  void GoogleAccounts::storeTokens(
      const std::string& accountId, OAuthTokens tokens, std::function<void(security::SecretStoreStatus)> callback,
      std::optional<std::uint64_t> connectGeneration
  ) {
    const bool hasRefreshToken = !tokens.refreshToken.empty();
    security::SecureBuffer refreshToken;
    if (hasRefreshToken) {
      refreshToken = secureBuffer(tokens.refreshToken);
      wipeString(tokens.refreshToken);
    }
    auto retainAccessToken = [this, accountId, connectGeneration, tokens = std::move(tokens),
                              callback = std::move(callback)](security::SecretStoreStatus status) mutable {
      if (connectGeneration ? *connectGeneration != m_connect.generation : !m_hooks.refreshCurrent()) {
        wipeString(tokens.accessToken);
        callback(security::SecretStoreStatus::Cancelled);
        return;
      }
      if (status == security::SecretStoreStatus::Success) {
        clearSession(accountId);
        m_sessions.insert_or_assign(
            accountId, Session{.accessToken = std::move(tokens.accessToken), .expiry = tokens.expiry}
        );
      }
      if (callback) {
        callback(status);
      }
    };

    if (!hasRefreshToken) {
      retainAccessToken(security::SecretStoreStatus::Success);
      return;
    }
    m_credentials.store(CredentialKind::RefreshToken, accountId, std::move(refreshToken), std::move(retainAccessToken));
  }

  void GoogleAccounts::clearSession(const std::string& accountId) {
    const auto it = m_sessions.find(accountId);
    if (it == m_sessions.end()) {
      return;
    }
    wipeString(it->second.accessToken);
    m_sessions.erase(it);
  }

} // namespace calendar
