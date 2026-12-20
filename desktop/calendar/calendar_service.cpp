#include "calendar/calendar_service.h"

#include "calendar/caldav_client.h"
#include "calendar/caldav_discovery.h"
#include "calendar/calendar_discovery_state.h"
#include "calendar/event_cache_store.h"
#include "calendar/event_merge.h"
#include "calendar/google_accounts.h"
#include "calendar/ical_fetch.h"
#include "calendar/ical_parser.h"
#include "calendar/sync_failure.h"
#include "calendar/vdir_reader.h"
#include "calendar/vdir_worker.h"
#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "net/http_client.h"
#include "security/secret_store.h"
#include "time/time_format.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <unistd.h>
#include <unordered_set>
#include <utility>

namespace {
  constexpr Logger kLog("calendar");
  constexpr const char* kCredentialOwner = "calendar_credentials";
  constexpr const char* kSecurityMigrationOwner = "security_migrations";
  constexpr const char* kCalendarCredentialMigration = "calendar_credentials_v1";
  constexpr const char* kCalendarDiscoveryOwner = "calendar_discovery";
  constexpr const char* kCalendarSyncOwner = "calendar_sync";
  constexpr const char* kICloudCalDavServerUrl = "https://caldav.icloud.com/";
  // Wide enough for month navigation in the control-center calendar (~1 year each way).
  constexpr auto kWindowBefore = std::chrono::hours{24 * 365};
  constexpr auto kWindowAfter = std::chrono::hours{24 * 365};

  std::int64_t toUnix(std::chrono::system_clock::time_point tp) {
    return std::chrono::duration_cast<std::chrono::seconds>(tp.time_since_epoch()).count();
  }

  std::string caldavServerUrl(const CalendarConfig::Account& account) {
    if (account.provider == "icloud") {
      return kICloudCalDavServerUrl;
    }
    if (account.provider == "custom") {
      return account.serverUrl;
    }
    return {};
  }

  std::vector<CalendarSource> sourcesFromCollections(const std::vector<calendar::CalDavCollection>& collections) {
    std::vector<CalendarSource> sources;
    sources.reserve(collections.size());
    for (const calendar::CalDavCollection& collection : collections) {
      if (collection.id.empty()) {
        continue;
      }
      sources.push_back({
          .id = collection.id,
          .name = collection.name,
      });
    }
    return sources;
  }

  // Whether this process can read the file at path, as libcurl must to load a client certificate or key.
  bool isReadableFile(const std::string& path) { return !path.empty() && ::access(path.c_str(), R_OK) == 0; }

} // namespace

CalendarService::CalendarService(
    ConfigService& configService, HttpClient& httpClient, security::SecretStore& secretStore,
    security::StorageKeyProvider& storageKeyProvider, NotificationManager* notifications
)
    : m_configService(configService), m_httpClient(httpClient), m_credentials(secretStore),
      m_googleAccounts(
          httpClient, m_credentials, notifications,
          {
              .accountDone = [this](
                                 const std::string& accountId, calendar::SyncFailure failure,
                                 std::vector<CalendarEvent> events
                             ) { accountDone(accountId, failure, std::move(events)); },
              .downloading =
                  [this](const std::string& accountId) { setSyncPhase(accountId, AccountStatus::Phase::Downloading); },
              .sourcesDiscovered =
                  [this](const std::string& accountId, const std::vector<CalendarSource>& sources) {
                    (void)m_configService.setStateString(
                        kCalendarDiscoveryOwner, accountId + "_calendars", calendar::serializeCalendarSources(sources)
                    );
                  },
              .authorized = [this] { m_nextRefreshAt = std::chrono::steady_clock::now(); },
              .changed = [this] { notifyChanged(); },
          }
      ),
      m_storageKeyProvider(storageKeyProvider), m_cacheStore(
                                                    storageKeyProvider,
                                                    [this] {
                                                      if (m_credentialChangeCallback) {
                                                        m_credentialChangeCallback();
                                                      }
                                                    }
                                                ),
      m_caldav(httpClient), m_vdirWorker(std::make_shared<calendar::VdirWorker>()) {}

CalendarService::~CalendarService() = default;

void CalendarService::initialize() {
  m_activeConfig = m_configService.config().calendar;
  loadLastSynced();
  m_configService.addReloadCallback([this] { onConfigReload(); });
  m_credentials.setChangeCallback([this] {
    // A Google account's authorization may have changed (accountStatus).
    ++m_syncStatusRevision;
    notifyChanged();
    if (m_credentialChangeCallback) {
      m_credentialChangeCallback();
    }
  });
  m_initialized = true;
  syncCachePersistence();
  initializeCredentials();
  updateVdirWatches();
}

calendar::CredentialMigration CalendarService::credentialMigration() {
  calendar::CredentialMigration migration;
  migration.complete = m_configService.stateBool(kSecurityMigrationOwner, kCalendarCredentialMigration).value_or(false);
  if (migration.complete) {
    return migration;
  }

  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    const auto append = [this, &migration, &account](std::string_view legacyName, calendar::CredentialKind kind) {
      const auto value = m_configService.stateString(kCredentialOwner, account.id + std::string(legacyName));
      if (value.has_value() && !value->empty()) {
        migration.credentials.push_back({
            .accountId = account.id,
            .kind = kind,
            .value = calendar::secureBuffer(*value),
        });
      }
    };
    if (account.credentialSource == CalendarCredentialSource::SecretService) {
      append("_password", calendar::CredentialKind::Password);
    }
    append("_refresh_token", calendar::CredentialKind::RefreshToken);
  }

  migration.finalize = [this] {
    if (!m_configService.clearStateOwner(kCredentialOwner)) {
      return false;
    }
    return m_configService.setStateBool(kSecurityMigrationOwner, kCalendarCredentialMigration, true);
  };
  return migration;
}

void CalendarService::initializeCredentials() {
  m_credentials.initialize(credentialMigration(), [this](security::SecretStoreStatus status) {
    m_credentialsInitialized = true;
    if (status != security::SecretStoreStatus::Success) {
      kLog.warn("calendar credential migration is pending");
    }
    if (m_activeConfig.enabled) {
      m_nextRefreshAt = std::chrono::steady_clock::now();
    }
    notifyChanged();
  });
}

void CalendarService::retryCredentialMigration() {
  m_credentials.retryMigration(credentialMigration(), [this](security::SecretStoreStatus status) {
    if (status == security::SecretStoreStatus::Success && m_activeConfig.enabled) {
      m_nextRefreshAt = std::chrono::steady_clock::now();
    }
    notifyChanged();
  });
}

CalendarService::ChangeCallbackId CalendarService::addChangeCallback(ChangeCallback callback) {
  if (!callback) {
    return 0;
  }
  const ChangeCallbackId id = m_nextCallbackId++;
  m_callbacks.emplace_back(id, std::move(callback));
  return id;
}

void CalendarService::removeChangeCallback(ChangeCallbackId callbackId) {
  if (callbackId == 0) {
    return;
  }
  std::erase_if(m_callbacks, [callbackId](const auto& entry) { return entry.first == callbackId; });
}

void CalendarService::notifyChanged() {
  for (auto& [id, callback] : m_callbacks) {
    (void)id;
    if (callback) {
      callback();
    }
  }
}

void CalendarService::syncCachePersistence() {
  if (!m_initialized) {
    return;
  }
  m_cacheStore.sync([this](calendar::EventCacheStore::Events events) {
    m_eventsByAccount = std::move(events);
    if (!m_eventsByAccount.empty()) {
      rebuildSnapshot();
    }
  });
}

void CalendarService::retryCachePersistence() { m_storageKeyProvider.retry(); }

bool CalendarService::clearEncryptedCacheForRecovery() { return m_cacheStore.clearForRecovery(); }

bool CalendarService::hasEncryptedCache() const { return m_cacheStore.hasEncryptedFile(); }

void CalendarService::onConfigReload() {
  const CalendarConfig& next = m_configService.config().calendar;
  if (next == m_activeConfig) {
    return;
  }
  m_activeConfig = next;
  // A refresh still running was started with the old config; its results are dropped.
  ++m_refreshGeneration;
  loadLastSynced();
  updateVdirWatches();
  std::unordered_set<std::string> activeAccountIds;
  activeAccountIds.reserve(m_activeConfig.accounts.size());
  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    activeAccountIds.insert(account.id);
  }
  m_credentials.retainAccounts(activeAccountIds);
  m_googleAccounts.retainSessions(activeAccountIds);
  if (!m_activeConfig.enabled) {
    m_eventsByAccount.clear();
    m_snapshot = CalendarSnapshot{};
    notifyChanged();
    return;
  }
  if (m_snapshot.valid) {
    // Drops the events of calendars that are no longer selected right away.
    rebuildSnapshot();
  }
  // Re-sync soon after any account/config change.
  m_nextRefreshAt = std::chrono::steady_clock::now();
  notifyChanged();
}

int CalendarService::pollTimeoutMs() const {
  const auto now = std::chrono::steady_clock::now();

  int timeout = -1;
  const auto consider = [&](std::chrono::steady_clock::time_point when) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(when - now).count();
    const int clamped = ms < 0 ? 0 : static_cast<int>(std::min<std::int64_t>(ms, 60000));
    timeout = timeout < 0 ? clamped : std::min(timeout, clamped);
  };

  if (m_vdirDebouncePending) {
    consider(m_vdirDebounceUntil);
  }
  if (const auto pollAt = m_googleAccounts.nextConnectPollAt(); pollAt.has_value()) {
    consider(*pollAt);
  }
  if (m_credentialsInitialized && m_activeConfig.enabled && !m_refreshing) {
    consider(m_nextRefreshAt);
  }
  return timeout;
}

void CalendarService::tick() {
  const auto now = std::chrono::steady_clock::now();

  if (m_vdirDebouncePending && now >= m_vdirDebounceUntil) {
    m_vdirDebouncePending = false;
    requestRefresh();
  }

  m_googleAccounts.tick(now);

  if (m_credentialsInitialized && m_activeConfig.enabled && !m_refreshing && now >= m_nextRefreshAt) {
    startRefresh();
  }
}

void CalendarService::addPollFds(std::vector<pollfd>& fds) {
  if (m_vdirInotify.fd() >= 0) {
    fds.push_back({.fd = m_vdirInotify.fd(), .events = POLLIN, .revents = 0});
  }
}

void CalendarService::dispatchPoll(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (m_vdirInotify.fd() >= 0 && startIdx < fds.size() && (fds[startIdx].revents & POLLIN) != 0) {
    bool changed = false;
    m_vdirInotify.drain([&](const inotify_event* event) {
      changed = true;
      if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) != 0) {
        if (auto it = m_watchedVdirWds.find(event->wd); it != m_watchedVdirWds.end()) {
          m_watchedVdirPaths.erase(it->second);
          m_watchedVdirWds.erase(it);
        }
      }
    });
    if (changed) {
      m_vdirDebouncePending = true;
      m_vdirDebounceUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds{300};
    }
  }
  tick();
}

void CalendarService::scheduleNextRefresh() {
  const int minutes = std::max<std::int32_t>(1, m_activeConfig.refreshMinutes);
  // Never postpone a refresh requested while the last one was running.
  m_nextRefreshAt = std::min(m_nextRefreshAt, std::chrono::steady_clock::now() + std::chrono::minutes{minutes});
}

void CalendarService::requestRefresh() {
  if (!m_activeConfig.enabled) {
    return;
  }
  m_nextRefreshAt = std::chrono::steady_clock::now();
  notifyChanged();
}

void CalendarService::startRefresh() {
  // Nothing is due until scheduleNextRefresh() or a request made while this refresh runs says so.
  m_nextRefreshAt = std::chrono::steady_clock::time_point::max();
  if (m_activeConfig.accounts.empty()) {
    scheduleNextRefresh();
    return;
  }
  m_refreshing = true;
  m_runningRefreshGeneration = m_refreshGeneration;
  m_pendingAccounts = m_activeConfig.accounts.size();
  // CalDAV finds its calendars and Google authorizes before downloading; the others download at once.
  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    m_syncPhases[account.id] = account.type == "caldav" || account.type == "google" ? AccountStatus::Phase::Connecting
                                                                                    : AccountStatus::Phase::Downloading;
  }
  ++m_syncStatusRevision;
  notifyChanged();
  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    if (account.type == "caldav") {
      fetchCalDav(account);
    } else if (account.type == "google") {
      const auto now = std::chrono::system_clock::now();
      m_googleAccounts.fetch(account, now - kWindowBefore, now + kWindowAfter);
    } else if (account.type == "ics") {
      fetchIcs(account);
    } else if (account.type == "vdir") {
      fetchVdir(account);
    } else {
      kLog.warn("unknown calendar account type '{}' for id {}", account.type, account.id);
      accountDone(account.id, calendar::SyncFailure::Configuration, {});
    }
  }
}

void CalendarService::accountDone(
    const std::string& accountId, calendar::SyncFailure failure, std::vector<CalendarEvent> events,
    const std::vector<std::string>& retainedSources
) {
  const bool outdated = m_runningRefreshGeneration != m_refreshGeneration;
  if (outdated) {
    kLog.debug("calendar account {} refreshed with an outdated config; dropping the result", accountId);
  } else if (failure == calendar::SyncFailure::None) {
    kLog.debug("calendar account {} refreshed: {} event(s)", accountId, events.size());
    std::vector<CalendarEvent>& stored = m_eventsByAccount[accountId];
    // Calendars that failed this time keep what they had.
    for (CalendarEvent& event : stored) {
      if (!event.sourceId.empty() && std::ranges::contains(retainedSources, event.sourceId)) {
        events.push_back(std::move(event));
      }
    }
    stored = std::move(events);
  } else {
    const auto it = m_eventsByAccount.find(accountId);
    const auto* status = failure == calendar::SyncFailure::Cancelled ? "was cancelled" : "failed";
    kLog.warn(
        "calendar account {} refresh {}; keeping {} previously loaded event(s)", accountId, status,
        it == m_eventsByAccount.end() ? 0 : it->second.size()
    );
  }
  m_syncPhases.erase(accountId);
  ++m_syncStatusRevision;
  if (!outdated) {
    recordSyncResult(accountId, failure);
  }
  if (m_pendingAccounts > 0) {
    --m_pendingAccounts;
  }
  if (m_pendingAccounts == 0) {
    m_refreshing = false;
    rebuildSnapshot();
    m_cacheStore.save(m_eventsByAccount);
    scheduleNextRefresh();
  }
  // Each account's status changes when it finishes, not only when the last one does.
  notifyChanged();
}

void CalendarService::recordSyncResult(const std::string& accountId, calendar::SyncFailure failure) {
  if (failure == calendar::SyncFailure::Cancelled) {
    return;
  }
  if (failure != calendar::SyncFailure::None) {
    m_lastFailures[accountId] = failure;
    return;
  }
  m_lastFailures.erase(accountId);
  const auto now = std::chrono::system_clock::now();
  m_lastSynced[accountId] = now;
  m_configService.setStateString(kCalendarSyncOwner, accountId + "_last_synced", std::to_string(toUnix(now)));
}

CalendarService::AccountStatus CalendarService::accountStatus(const CalendarConfig::Account& account) const {
  AccountStatus status;
  if (const auto it = m_lastSynced.find(account.id); it != m_lastSynced.end()) {
    status.lastSynced = it->second;
  }
  const bool google = account.type == "google";
  // A Google account's stored authorization is known before any sync: when it was last looked up.
  if (google && m_credentials.refreshTokenLocked(account.id)) {
    status.failure = calendar::SyncFailure::CredentialsLocked;
  } else if (google && m_credentials.refreshTokenMissing(account.id)) {
    status.failure = calendar::SyncFailure::Credentials;
  } else if (const auto it = m_lastFailures.find(account.id); it != m_lastFailures.end()) {
    status.failure = it->second;
  }
  if (const auto it = m_syncPhases.find(account.id); it != m_syncPhases.end()) {
    status.phase = it->second;
  }
  if (status.failure == calendar::SyncFailure::CredentialsLocked) {
    status.action = AccountStatus::Action::Retry;
  } else if (
      google
      && (status.failure == calendar::SyncFailure::Credentials
          || status.failure == calendar::SyncFailure::Authentication)
  ) {
    status.action = AccountStatus::Action::Reconnect;
  }
  return status;
}

std::string CalendarService::accountStatusText(const CalendarConfig::Account& account) const {
  const AccountStatus status = accountStatus(account);
  if (status.phase.has_value()) {
    return i18n::tr(
        status.phase == AccountStatus::Phase::Connecting ? "calendar.sync.connecting" : "calendar.sync.downloading"
    );
  }
  if (status.failure.has_value()) {
    return i18n::tr(
        "calendar.sync.failed", "reason",
        i18n::tr(calendar::syncFailureMessageKey(*status.failure, account.type == "google"))
    );
  }
  if (status.lastSynced.has_value()) {
    return i18n::tr("calendar.sync.synced", "when", formatTimeAgo(*status.lastSynced));
  }
  return i18n::tr("calendar.sync.not-synced");
}

void CalendarService::setSyncPhase(const std::string& accountId, AccountStatus::Phase phase) {
  m_syncPhases[accountId] = phase;
  ++m_syncStatusRevision;
  notifyChanged();
}

void CalendarService::loadLastSynced() {
  m_lastSynced.clear();
  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    const auto stored = m_configService.stateString(kCalendarSyncOwner, account.id + "_last_synced");
    if (!stored.has_value()) {
      continue;
    }
    try {
      m_lastSynced[account.id] = std::chrono::system_clock::time_point{std::chrono::seconds{std::stoll(*stored)}};
    } catch (const std::exception&) {
      kLog.debug("ignoring invalid last sync time for calendar account {}", account.id);
    }
  }
}

void CalendarService::rebuildSnapshot() {
  // Drop the sync status of accounts no longer configured.
  const auto unconfigured = [&](const auto& entry) {
    return !std::ranges::contains(m_activeConfig.accounts, entry.first, &CalendarConfig::Account::id);
  };
  const auto removed = std::erase_if(m_lastFailures, unconfigured) + std::erase_if(m_lastSynced, unconfigured);
  if (removed > 0) {
    ++m_syncStatusRevision;
  }
  // Drop cached events for accounts no longer configured.
  for (auto it = m_eventsByAccount.begin(); it != m_eventsByAccount.end();) {
    const bool stillConfigured =
        std::ranges::contains(m_activeConfig.accounts, it->first, &CalendarConfig::Account::id);
    it = stillConfigured ? std::next(it) : m_eventsByAccount.erase(it);
  }
  // Drop cached events of CalDAV calendars no longer selected. An empty selection means all calendars.
  for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
    const auto it = m_eventsByAccount.find(account.id);
    if (account.type != "caldav" || account.calendars.empty() || it == m_eventsByAccount.end()) {
      continue;
    }
    std::erase_if(it->second, [&account](const CalendarEvent& event) {
      return !event.sourceId.empty() && !std::ranges::contains(account.calendars, event.sourceId);
    });
  }
  for (auto it = m_discoveredVdirPathsByAccount.begin(); it != m_discoveredVdirPathsByAccount.end();) {
    const bool stillConfigured =
        std::ranges::contains(m_activeConfig.accounts, it->first, &CalendarConfig::Account::id);
    it = stillConfigured ? std::next(it) : m_discoveredVdirPathsByAccount.erase(it);
  }

  m_snapshot.events = calendar::mergeCalendarEvents(
      m_eventsByAccount, m_activeConfig.dedupeEvents, m_activeConfig.dedupeIgnorePatterns
  );
  m_snapshot.valid = true;
}

void CalendarService::fetchCalDav(const CalendarConfig::Account& account) {
  const std::string serverUrl = caldavServerUrl(account);
  const std::string username = account.username;
  if (serverUrl.empty() || username.empty()) {
    kLog.warn("caldav account {} is missing server_url/username", account.id);
    accountDone(account.id, calendar::SyncFailure::Configuration, {});
    return;
  }

  std::shared_ptr<const HttpTlsClientCert> tls;
  if (!account.clientCertFile.empty() || !account.clientKeyFile.empty()) {
    // libcurl would only report an unreadable file as a failed connection.
    if (!isReadableFile(account.clientCertFile) || !isReadableFile(account.clientKeyFile)) {
      kLog.warn("caldav account {} client_cert_file or client_key_file is not readable", account.id);
      accountDone(account.id, calendar::SyncFailure::ClientCertificate, {});
      return;
    }
    auto material = std::make_shared<HttpTlsClientCert>();
    material->clientCertPath = account.clientCertFile;
    material->clientKeyPath = account.clientKeyFile;
    tls = std::move(material);
  }

  lookupCalDavPassword(
      account,
      [this, account, serverUrl, username,
       tls](security::SecretStoreStatus status, const calendar::CalendarCredentialStore::Secret& password) mutable {
        if (status != security::SecretStoreStatus::Success || !password || password->empty()) {
          if (status == security::SecretStoreStatus::NotFound) {
            kLog.warn("caldav account {} has no stored password", account.id);
          }
          accountDone(account.id, calendar::credentialFailure(status, account.credentialSource), {});
          return;
        }

        const auto now = std::chrono::system_clock::now();
        const std::string accountId = account.id;
        const std::string accountColor = account.color;
        const std::vector<std::string> selectedCalendars = account.calendars;
        const bool allowRedirectAuth = account.provider == "icloud";

        calendar::discoverCalDavCollections(
            m_httpClient, serverUrl, username, password, allowRedirectAuth, tls,
            [this, accountId, username, password, accountColor, selectedCalendars, allowRedirectAuth, tls,
             now](calendar::SyncFailure discoveryFailure, std::vector<calendar::CalDavCollection> collections) {
              if (discoveryFailure != calendar::SyncFailure::None) {
                accountDone(accountId, discoveryFailure, {});
                return;
              }
              setSyncPhase(accountId, AccountStatus::Phase::Downloading);

              const std::vector<CalendarSource> discoveredSources = sourcesFromCollections(collections);
              m_configService.setStateString(
                  kCalendarDiscoveryOwner, accountId + "_calendars",
                  calendar::serializeCalendarSources(discoveredSources)
              );

              const std::vector<std::string> selectedIds =
                  calendar::selectedCalendarSourceIds(discoveredSources, selectedCalendars);
              std::erase_if(collections, [&](const calendar::CalDavCollection& collection) {
                return !std::ranges::contains(selectedIds, collection.id);
              });

              if (collections.empty()) {
                kLog.warn("caldav account {} has no selected calendars after discovery", accountId);
                accountDone(accountId, calendar::SyncFailure::NoCalendars, {});
                return;
              }

              struct FetchContext {
                CalendarService* service = nullptr;
                std::string accountId;
                std::size_t pending = 0;
                bool anyOk = false;
                calendar::SyncFailure firstFailure = calendar::SyncFailure::None;
                std::vector<CalendarEvent> events;
                std::vector<std::string> failedSources;
              };
              auto ctx = std::make_shared<FetchContext>();
              ctx->service = this;
              ctx->accountId = accountId;
              ctx->pending = collections.size();

              for (const calendar::CalDavCollection& collection : collections) {
                calendar::CalDavAccount caldav;
                caldav.url = collection.url;
                caldav.username = username;
                caldav.password = password;
                caldav.calendarName = collection.name;
                caldav.color = accountColor.empty() ? collection.color : accountColor;
                caldav.tls = tls;

                m_caldav.fetchEvents(
                    caldav, now - kWindowBefore, now + kWindowAfter, allowRedirectAuth,
                    [ctx, calendarName = collection.name,
                     sourceId = collection.id](calendar::SyncFailure failure, std::vector<CalendarEvent> events) {
                      if (failure == calendar::SyncFailure::None) {
                        ctx->anyOk = true;
                        for (CalendarEvent& event : events) {
                          event.sourceId = sourceId;
                        }
                        ctx->events.insert(
                            ctx->events.end(), std::make_move_iterator(events.begin()),
                            std::make_move_iterator(events.end())
                        );
                      } else {
                        kLog.warn("caldav account {}: calendar '{}' failed to load", ctx->accountId, calendarName);
                        ctx->failedSources.push_back(sourceId);
                        if (ctx->firstFailure == calendar::SyncFailure::None) {
                          ctx->firstFailure = failure;
                        }
                      }
                      if (ctx->pending > 0) {
                        --ctx->pending;
                      }
                      if (ctx->pending == 0) {
                        // Calendars that synced are updated; those that failed keep their previous events.
                        ctx->service->accountDone(
                            ctx->accountId, ctx->anyOk ? calendar::SyncFailure::None : ctx->firstFailure,
                            std::move(ctx->events), ctx->failedSources
                        );
                      }
                    }
                );
              }
            }
        );
      }
  );
}

void CalendarService::lookupCalDavPassword(
    const CalendarConfig::Account& account, calendar::CalendarCredentialStore::LookupCallback callback
) {
  if (account.credentialSource == CalendarCredentialSource::SecretService) {
    m_credentials.lookupPassword(account.id, std::move(callback));
    return;
  }

  calendar::CredentialFileResult result = calendar::readCredentialFile(account.passwordFile);
  if (result.status == calendar::CredentialFileStatus::Success) {
    callback(security::SecretStoreStatus::Success, std::make_shared<security::SecureBuffer>(std::move(result.value)));
    return;
  }

  switch (result.status) {
  case calendar::CredentialFileStatus::NotFound:
    kLog.warn("caldav account {} password_file does not exist", account.id);
    callback(security::SecretStoreStatus::NotFound, {});
    return;
  case calendar::CredentialFileStatus::PermissionDenied:
    kLog.warn("caldav account {} password_file is not readable", account.id);
    callback(security::SecretStoreStatus::DeniedOrLocked, {});
    return;
  case calendar::CredentialFileStatus::Invalid:
    kLog.warn("caldav account {} password_file is empty, invalid, or too large", account.id);
    callback(security::SecretStoreStatus::BackendError, {});
    return;
  case calendar::CredentialFileStatus::IoError:
    kLog.warn("caldav account {} password_file could not be read", account.id);
    callback(security::SecretStoreStatus::BackendError, {});
    return;
  case calendar::CredentialFileStatus::Success:
    break;
  }
  callback(security::SecretStoreStatus::BackendError, {});
}

void CalendarService::fetchIcs(const CalendarConfig::Account& account) {
  const auto now = std::chrono::system_clock::now();
  calendar::fetchIcsCalendar(
      m_httpClient, account, now - kWindowBefore, now + kWindowAfter,
      [this, accountId = account.id](calendar::SyncFailure failure, std::vector<CalendarEvent> events) {
        accountDone(accountId, failure, std::move(events));
      }
  );
}

void CalendarService::updateVdirWatches() {
  if (m_vdirInotify.fd() < 0) {
    return;
  }

  std::unordered_set<std::string> desired;
  if (m_activeConfig.enabled) {
    for (const CalendarConfig::Account& account : m_activeConfig.accounts) {
      if (account.type != "vdir") {
        continue;
      }
      const std::filesystem::path rootPath =
          account.path.empty() ? calendar::defaultVdirPath() : std::filesystem::path(account.path);
      std::error_code ec;
      if (!std::filesystem::exists(rootPath, ec) || !std::filesystem::is_directory(rootPath, ec)) {
        continue;
      }

      desired.insert(rootPath.lexically_normal().string());
      if (auto it = m_discoveredVdirPathsByAccount.find(account.id); it != m_discoveredVdirPathsByAccount.end()) {
        for (const auto& p : it->second) {
          if (std::filesystem::is_directory(p, ec)) {
            desired.insert(p.lexically_normal().string());
          }
        }
      }
    }
  }

  // Drop watches no longer desired
  for (auto it = m_watchedVdirPaths.begin(); it != m_watchedVdirPaths.end();) {
    if (!desired.contains(it->first.string())) {
      m_vdirInotify.unwatch(it->second);
      m_watchedVdirWds.erase(it->second);
      it = m_watchedVdirPaths.erase(it);
    } else {
      ++it;
    }
  }

  // Add newly desired watches
  constexpr std::uint32_t mask =
      IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_TO | IN_MOVED_FROM | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF;
  for (const auto& pathStr : desired) {
    const std::filesystem::path path(pathStr);
    if (m_watchedVdirPaths.contains(path)) {
      continue;
    }
    const auto wd = m_vdirInotify.watch(path, mask);
    if (!wd.has_value()) {
      continue;
    }
    m_watchedVdirPaths.emplace(path, *wd);
    m_watchedVdirWds.emplace(*wd, path);
  }
}

void CalendarService::fetchVdir(const CalendarConfig::Account& account) {
  const std::filesystem::path rootPath =
      account.path.empty() ? calendar::defaultVdirPath() : std::filesystem::path(account.path);

  const auto now = std::chrono::system_clock::now();
  const auto windowStart = now - kWindowBefore;
  const auto windowEnd = now + kWindowAfter;

  const std::string accountId = account.id;

  calendar::VdirWorker::Request request{
      .accountId = account.id,
      .displayName = account.displayName,
      .color = account.color,
      .configuredCalendars = account.calendars,
      .rootPath = rootPath,
      .windowStart = windowStart,
      .windowEnd = windowEnd,
      .callback = [this, accountId](
                      calendar::SyncFailure failure, const std::vector<CalendarSource>& sources,
                      std::vector<std::filesystem::path> watchedPaths, std::vector<CalendarEvent> events
                  ) {
        if (failure == calendar::SyncFailure::None) {
          m_configService.setStateString(
              kCalendarDiscoveryOwner, accountId + "_calendars", calendar::serializeCalendarSources(sources)
          );
        }
        m_discoveredVdirPathsByAccount[accountId] = std::move(watchedPaths);
        updateVdirWatches();
        accountDone(accountId, failure, std::move(events));
      },
  };

  if (!m_vdirWorker || !m_vdirWorker->enqueue(std::move(request))) {
    accountDone(account.id, calendar::SyncFailure::Cancelled, {});
  }
}

void CalendarService::connectGoogleAccount(const std::string& accountId, const std::string& activationToken) {
  const bool configured = std::ranges::any_of(m_activeConfig.accounts, [&](const CalendarConfig::Account& a) {
    return a.id == accountId && a.type == "google";
  });
  m_googleAccounts.connect(accountId, configured, activationToken);
}

void CalendarService::saveCalDavAccount(
    const std::string& accountId, CalendarCredentialSource credentialSource, const std::string& passwordFile,
    std::string password, ConfigMutation persistConfig, CredentialOperationCallback callback
) {
  if (!persistConfig || !callback) {
    return;
  }

  if (credentialSource == CalendarCredentialSource::File) {
    calendar::wipeString(password);
    if (passwordFile.empty()
        || !std::filesystem::path(passwordFile).is_absolute()
        || calendar::readCredentialFile(passwordFile).status != calendar::CredentialFileStatus::Success) {
      callback(CredentialOperationResult::FileError);
      return;
    }
    callback(persistConfig() ? CredentialOperationResult::Success : CredentialOperationResult::ConfigError);
    return;
  }

  if (password.empty()) {
    m_credentials.lookupPassword(
        accountId,
        [persistConfig = std::move(persistConfig), callback = std::move(callback)](
            security::SecretStoreStatus status, const calendar::CalendarCredentialStore::Secret& passwordValue
        ) mutable {
          if (status != security::SecretStoreStatus::Success || !passwordValue || passwordValue->empty()) {
            callback(
                status == security::SecretStoreStatus::Success ? CredentialOperationResult::MissingCredential
                                                               : operationResult(status)
            );
            return;
          }
          callback(persistConfig() ? CredentialOperationResult::Success : CredentialOperationResult::ConfigError);
        }
    );
    return;
  }

  auto newPassword = std::make_shared<security::SecureBuffer>(calendar::secureBuffer(password));
  calendar::wipeString(password);
  m_credentials.lookupPassword(
      accountId,
      [this, accountId, newPassword = std::move(newPassword), persistConfig = std::move(persistConfig),
       callback = std::move(callback)](
          security::SecretStoreStatus lookupStatus, calendar::CalendarCredentialStore::Secret oldPassword
      ) mutable {
        if (lookupStatus != security::SecretStoreStatus::Success
            && lookupStatus != security::SecretStoreStatus::NotFound) {
          callback(operationResult(lookupStatus));
          return;
        }
        m_credentials.storePassword(
            accountId, std::move(*newPassword),
            [this, accountId, oldPassword = std::move(oldPassword), persistConfig = std::move(persistConfig),
             callback = std::move(callback)](security::SecretStoreStatus storeStatus) mutable {
              if (storeStatus != security::SecretStoreStatus::Success) {
                callback(operationResult(storeStatus));
                return;
              }
              if (persistConfig()) {
                callback(CredentialOperationResult::Success);
                return;
              }

              const auto cleanupDone = [callback = std::move(callback)](security::SecretStoreStatus cleanupStatus) {
                const bool cleaned = cleanupStatus == security::SecretStoreStatus::Success
                    || cleanupStatus == security::SecretStoreStatus::NotFound;
                callback(cleaned ? CredentialOperationResult::ConfigError : CredentialOperationResult::CleanupError);
              };
              if (oldPassword) {
                m_credentials.storePassword(
                    accountId, security::SecureBuffer(oldPassword->bytes()), std::move(cleanupDone)
                );
              } else {
                m_credentials.erasePassword(accountId, std::move(cleanupDone));
              }
            }
        );
      }
  );
}

void CalendarService::deleteAccount(
    const std::string& accountId, ConfigMutation removeConfig, CredentialOperationCallback callback
) {
  if (!removeConfig || !callback) {
    return;
  }
  const auto account = std::ranges::find(m_activeConfig.accounts, accountId, &CalendarConfig::Account::id);
  if (account == m_activeConfig.accounts.end()) {
    callback(CredentialOperationResult::ConfigError);
    return;
  }
  if (account->type == "caldav" && account->credentialSource == CalendarCredentialSource::File) {
    m_googleAccounts.clearSession(accountId);
    callback(removeConfig() ? CredentialOperationResult::Success : CredentialOperationResult::ConfigError);
    return;
  }
  m_credentials.eraseAccount(
      accountId,
      [this, accountId, removeConfig = std::move(removeConfig),
       callback = std::move(callback)](security::SecretStoreStatus status) mutable {
        if (status != security::SecretStoreStatus::Success && status != security::SecretStoreStatus::NotFound) {
          callback(operationResult(status));
          return;
        }
        m_googleAccounts.clearSession(accountId);
        callback(removeConfig() ? CredentialOperationResult::Success : CredentialOperationResult::ConfigError);
      }
  );
}

CalendarService::CredentialOperationResult CalendarService::operationResult(security::SecretStoreStatus status) {
  switch (status) {
  case security::SecretStoreStatus::Success:
    return CredentialOperationResult::Success;
  case security::SecretStoreStatus::NotFound:
    return CredentialOperationResult::MissingCredential;
  case security::SecretStoreStatus::Unavailable:
    return CredentialOperationResult::Unavailable;
  case security::SecretStoreStatus::Cancelled:
    return CredentialOperationResult::Cancelled;
  case security::SecretStoreStatus::DeniedOrLocked:
    return CredentialOperationResult::DeniedOrLocked;
  case security::SecretStoreStatus::BackendError:
    return CredentialOperationResult::BackendError;
  }
  return CredentialOperationResult::BackendError;
}
