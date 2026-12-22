#pragma once

#include "calendar/caldav_client.h"
#include "calendar/calendar_credential_store.h"
#include "calendar/calendar_types.h"
#include "calendar/event_cache_store.h"
#include "calendar/google_accounts.h"
#include "calendar/sync_failure.h"
#include "calendar/vdir_worker.h"
#include "config/config_types.h"
#include "core/inotify/inotify.h"
#include "security/storage_key_provider.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <poll.h>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ConfigService;
class HttpClient;
class NotificationManager;
namespace security {
  class SecretStore;
}

// Background service that syncs configured online calendars (CalDAV directly, Google via the
// api.noctalia.dev OAuth broker) and exposes a merged, read-only event snapshot. Modeled on
// WeatherService: timer-driven via pollTimeoutMs()/tick(), durable credentials come from the
// account's explicit source, and an encrypted disk cache provides last-known-good data across
// restarts and network failures.
class CalendarService {
public:
  using ChangeCallback = std::function<void()>;
  using ChangeCallbackId = std::uint64_t;
  using ConnectState = calendar::ConnectState;
  using CachePersistenceState = calendar::CachePersistenceState;
  enum class CredentialOperationResult : std::uint8_t {
    Success,
    MissingCredential,
    Unavailable,
    Cancelled,
    DeniedOrLocked,
    BackendError,
    FileError,
    ConfigError,
    CleanupError,
  };
  using ConfigMutation = std::function<bool()>;
  using CredentialOperationCallback = std::function<void(CredentialOperationResult)>;

  CalendarService(
      ConfigService& configService, HttpClient& httpClient, security::SecretStore& secretStore,
      security::StorageKeyProvider& storageKeyProvider, NotificationManager* notifications = nullptr
  );
  ~CalendarService();

  void initialize();
  [[nodiscard]] ChangeCallbackId addChangeCallback(ChangeCallback callback);
  void removeChangeCallback(ChangeCallbackId callbackId);
  void setCredentialChangeCallback(ChangeCallback callback) { m_credentialChangeCallback = std::move(callback); }

  int pollTimeoutMs() const;
  void tick();
  void addPollFds(std::vector<pollfd>& fds);
  void dispatchPoll(const std::vector<pollfd>& fds, std::size_t startIdx);

  bool enabled() const noexcept { return m_activeConfig.enabled; }
  bool hasData() const noexcept { return m_snapshot->valid; }
  const CalendarSnapshot& snapshot() const noexcept { return *m_snapshot; }
  std::shared_ptr<const CalendarSnapshot> sharedSnapshot() const {
    std::scoped_lock lock(m_snapshotMutex);
    return m_snapshot;
  }

  // Start the Google OAuth Connect flow for a configured google account (opens a browser).
  void connectGoogleAccount(const std::string& accountId, const std::string& activationToken = {});
  void saveCalDavAccount(
      const std::string& accountId, CalendarCredentialSource credentialSource, const std::string& passwordFile,
      std::string password, ConfigMutation persistConfig, CredentialOperationCallback callback
  );
  void deleteAccount(const std::string& accountId, ConfigMutation removeConfig, CredentialOperationCallback callback);
  void reopenCredentials();
  void syncCachePersistence();
  void retryCachePersistence();
  [[nodiscard]] bool clearEncryptedCacheForRecovery();
  // Schedule an immediate sync (used after saving CalDAV credentials).
  void requestRefresh();
  ConnectState connectState() const noexcept { return m_googleAccounts.connectState(); }
  const std::string& connectingAccountId() const noexcept { return m_googleAccounts.connectingAccountId(); }
  calendar::CredentialState credentialState() const noexcept { return m_credentials.state(); }
  bool hasMissingRefreshTokens() const { return m_credentials.anyRefreshTokenMissing(); }
  // What an account's Settings row shows, the same way for every account type: why its sync is failing and
  // what fixes it, or when it last synced.
  struct AccountStatus {
    enum class Action : std::uint8_t {
      Edit,      // in the account's settings
      Retry,     // once the keyring holding its credentials is unlocked
      Reconnect, // a Google account's authorization
    };
    enum class Phase : std::uint8_t {
      Connecting,  // finding the calendars, or authorizing
      Downloading, // the events
    };
    // While the account syncs.
    std::optional<Phase> phase;
    // Why its last sync failed.
    std::optional<calendar::SyncFailure> failure;
    std::optional<std::chrono::system_clock::time_point> lastSynced;
    Action action = Action::Edit;
  };
  AccountStatus accountStatus(const CalendarConfig::Account& account) const;
  std::vector<CalendarSource> accountSources(std::string_view id) const;
  // The status as one line, as the account's Settings row shows it.
  std::string accountStatusText(const CalendarConfig::Account& account) const;
  // Changes whenever an account's status does, so a view can refresh only then.
  std::uint64_t syncStatusRevision() const noexcept { return m_syncStatusRevision; }
  CachePersistenceState cachePersistenceState() const noexcept { return m_cacheStore.state(); }
  bool hasEncryptedCache() const;

private:
  void onConfigReload();
  void notifyChanged();
  bool canStartRefresh() const;
  void storeSources(const std::string& accountId, const std::vector<CalendarSource>& sources);
  void startRefresh();
  // `retainedSources` lists the calendars of the account that failed to load; their previous events are kept.
  void accountDone(
      const std::string& accountId, calendar::SyncFailure failure, std::vector<CalendarEvent> events,
      const std::vector<std::string>& retainedSources = {}
  );
  // Records the account's latest failure, or its last successful sync.
  void recordSyncResult(const std::string& accountId, calendar::SyncFailure failure);
  void loadLastSynced();
  void setSyncPhase(const std::string& accountId, AccountStatus::Phase phase);
  void rebuildSnapshot();
  void savePrunedCache();
  void scheduleNextRefresh();

  void fetchCalDav(const CalendarConfig::Account& account);
  void lookupCalDavPassword(
      const CalendarConfig::Account& account, calendar::CalendarCredentialStore::LookupCallback callback
  );
  void fetchIcs(const CalendarConfig::Account& account);
  void fetchVdir(const CalendarConfig::Account& account);
  void updateVdirWatches();
  void initializeCredentials();
  CredentialOperationCallback beginCredentialMutation(CredentialOperationCallback callback);
  // A null replacement removes the credential. The old value is kept until the config commits.
  void changeCredential(
      calendar::CredentialKind kind, const std::string& id, std::shared_ptr<security::SecureBuffer> replacement,
      ConfigMutation commit, CredentialOperationCallback done
  );
  static CredentialOperationResult operationResult(security::SecretStoreStatus status);

  ConfigService& m_configService;
  HttpClient& m_httpClient;
  CalendarConfig m_activeConfig;
  std::vector<std::pair<ChangeCallbackId, ChangeCallback>> m_callbacks;
  ChangeCallbackId m_nextCallbackId = 1;
  ChangeCallback m_credentialChangeCallback;

  calendar::CalendarCredentialStore m_credentials;
  calendar::GoogleAccounts m_googleAccounts;
  security::StorageKeyProvider& m_storageKeyProvider;
  calendar::EventCacheStore m_cacheStore;

  mutable std::mutex m_snapshotMutex;
  std::shared_ptr<const CalendarSnapshot> m_snapshot = std::make_shared<CalendarSnapshot>();
  std::map<std::string, std::vector<CalendarEvent>> m_eventsByAccount;
  // When the keyring is locked, discard replaced accounts on the next successful cache load.
  std::unordered_set<std::string> m_invalidatedCacheAccounts;
  std::chrono::steady_clock::time_point m_nextRefreshAt;
  bool m_refreshing = false;
  // Bumped on every config change; results of a refresh started under an older generation are dropped.
  std::uint64_t m_refreshGeneration = 0;
  std::uint64_t m_runningRefreshGeneration = 0;
  bool m_credentialsInitialized = false;
  bool m_credentialMutationPending = false;
  bool m_initialized = false;
  std::size_t m_pendingAccounts = 0;
  std::map<std::string, calendar::SyncFailure> m_lastFailures;
  std::map<std::string, std::chrono::system_clock::time_point> m_lastSynced;
  std::map<std::string, AccountStatus::Phase> m_syncPhases;
  std::uint64_t m_syncStatusRevision = 0;
  calendar::CalDavClient m_caldav;
  Inotify m_vdirInotify;
  std::map<std::filesystem::path, int> m_watchedVdirPaths;
  std::map<int, std::filesystem::path> m_watchedVdirWds;
  std::chrono::steady_clock::time_point m_vdirDebounceUntil;
  bool m_vdirDebouncePending = false;
  std::shared_ptr<calendar::VdirWorker> m_vdirWorker;
  std::map<std::string, std::vector<std::filesystem::path>> m_discoveredVdirPathsByAccount;
};
