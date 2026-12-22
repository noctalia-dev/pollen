#pragma once

#include "calendar/calendar_credential_store.h"
#include "calendar/calendar_types.h"
#include "calendar/google_client.h"
#include "calendar/google_oauth.h"
#include "calendar/sync_failure.h"
#include "config/config_types.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class HttpClient;
class NotificationManager;

namespace calendar {

  enum class ConnectState : std::uint8_t { Idle, Pending, Success, Failed };

  // Google calendar accounts: the OAuth connect flow (browser consent, then polling the token broker),
  // cached access tokens refreshed from the stored refresh token, and event downloads.
  class GoogleAccounts {
  public:
    struct Hooks {
      std::function<void(const std::string& accountId, SyncFailure failure, std::vector<CalendarEvent> events)>
          accountDone;
      std::function<bool()> refreshCurrent;
      std::function<void(const std::string& accountId)> downloading;
      std::function<void(const std::string& accountId, const std::vector<CalendarSource>& sources)> sourcesDiscovered;
      // A connect flow stored new credentials; sync now.
      std::function<void()> authorized;
      // The connect state changed.
      std::function<void()> changed;
    };

    GoogleAccounts(
        HttpClient& httpClient, CalendarCredentialStore& credentials, NotificationManager* notifications, Hooks hooks
    );

    // Starts the connect flow (opens a browser); `configured` says whether a google account with that id exists.
    void connect(const std::string& accountId, bool configured, const std::string& activationToken);
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> nextConnectPollAt() const;
    void tick(std::chrono::steady_clock::time_point now);
    [[nodiscard]] ConnectState connectState() const noexcept { return m_connect.state; }
    [[nodiscard]] const std::string& connectingAccountId() const noexcept { return m_connect.accountId; }

    void fetch(
        const CalendarConfig::Account& account, std::chrono::system_clock::time_point windowStart,
        std::chrono::system_clock::time_point windowEnd
    );
    // Forgets access tokens and cancels consent for accounts no longer configured.
    void retainSessions(const std::unordered_set<std::string>& accountIds);

  private:
    struct ConnectFlow {
      ConnectState state = ConnectState::Idle;
      std::string accountId;
      std::string pollToken;
      bool inFlight = false;
      std::uint64_t generation = 0;
      std::chrono::steady_clock::time_point deadline;
      std::chrono::steady_clock::time_point nextPollAt;
    };
    struct Session {
      std::string accessToken;
      std::chrono::system_clock::time_point expiry;
    };

    void clearSession(const std::string& accountId);
    void pollConnect();
    void
    refreshToken(const std::string& accountId, std::function<void(SyncFailure failure, std::string accessToken)> cb);
    void fetchWithToken(
        const std::string& accountId, const std::vector<std::string>& selectedCalendars, const std::string& accessToken,
        bool allowRefreshRetry
    );
    void storeTokens(
        const std::string& accountId, OAuthTokens tokens, std::function<void(security::SecretStoreStatus)> callback,
        std::optional<std::uint64_t> connectGeneration = {}
    );
    void notifyConnectFailure(const std::string& body) const;
    void notifyCredentialLocked() const;

    GoogleOAuthBroker m_oauth;
    GoogleClient m_google;
    CalendarCredentialStore& m_credentials;
    NotificationManager* m_notifications = nullptr;
    Hooks m_hooks;
    ConnectFlow m_connect;
    std::shared_ptr<void> m_lifetime = std::make_shared<int>(0);
    std::map<std::string, Session> m_sessions;
    bool m_lockedNotificationShown = false;
    std::chrono::system_clock::time_point m_windowStart;
    std::chrono::system_clock::time_point m_windowEnd;
  };

} // namespace calendar
