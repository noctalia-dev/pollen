#include "calendar/account_manager.h"

#include "calendar/calendar_discovery_state.h"
#include "calendar/calendar_service.h"
#include "calendar/vdir_reader.h"
#include "config/config_service.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/commands.h"
#include "render/core/color.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <curl/curl.h>
#include <filesystem>
#include <sodium.h>
#include <unistd.h>

namespace calendar {
  namespace {
    namespace wire = pollen::desktop::ipc::calendar;
    namespace cmd = pollen::desktop::ipc::cmd;
    using Json = nlohmann::json;
    using Account = CalendarConfig::Account;
    using Result = CalendarService::CredentialOperationResult;
    using Overrides = std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>;

    std::string newToken() {
      unsigned char bytes[16];
      randombytes_buf(bytes, sizeof(bytes));
      char hex[2 * sizeof(bytes) + 1];
      return sodium_bin2hex(hex, sizeof(hex), bytes, sizeof(bytes));
    }

    const char* resultCode(Result result) {
      switch (result) {
      case Result::Success:
        return wire::success;
      case Result::MissingCredential:
        return wire::missingCredential;
      case Result::Unavailable:
        return wire::unavailable;
      case Result::Cancelled:
        return wire::cancelled;
      case Result::DeniedOrLocked:
        return wire::locked;
      case Result::BackendError:
        return wire::backendError;
      case Result::FileError:
        return wire::fileError;
      case Result::ConfigError:
        return wire::configError;
      case Result::CleanupError:
        return wire::cleanupError;
      }
      std::unreachable();
    }

    const char* connectCode(ConnectState state) {
      switch (state) {
      case ConnectState::Idle:
        return wire::idle;
      case ConnectState::Pending:
        return wire::pending;
      case ConnectState::Success:
        return wire::success;
      case ConnectState::Failed:
        return wire::failed;
      }
      std::unreachable();
    }

    bool managedEndpoint(const Account& account) {
      return account.credentialSource == CalendarCredentialSource::File
          || !account.clientCertFile.empty()
          || !account.clientKeyFile.empty();
    }

    bool supported(const Account& account) {
      return account.type == wire::google
          || account.type == wire::ics
          || account.type == wire::vdir
          || (account.type == wire::caldav && (account.provider == wire::custom || account.provider == wire::icloud));
    }

    bool validUrl(const std::string& url, bool subscription) {
      const auto sep = url.find("://");
      if (sep == url.npos || sep + 3 == url.size() || url[sep + 3] == '/' || url.find_first_of("\r\n\t") != url.npos) {
        return false;
      }
      const auto scheme = StringUtils::toLower(std::string_view(url).substr(0, sep));
      if (scheme != "https" && !(subscription && (scheme == "http" || scheme == "webcal" || scheme == "webcals"))) {
        return false;
      }
      std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
      return parsed
          && curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), CURLU_DISALLOW_USER | CURLU_NON_SUPPORT_SCHEME)
          == CURLUE_OK;
    }

    bool validString(const Json& value) {
      return value.is_string() && !value.get_ref<const std::string&>().contains('\0');
    }

    bool hasOnly(const Json& object, std::initializer_list<std::string_view> keys) {
      for (auto it = object.begin(); it != object.end(); ++it) {
        if (!std::ranges::contains(keys, it.key())) {
          return false;
        }
      }
      return true;
    }

    // Only changed leaves become overrides. In particular a rename must not pin a file-defined endpoint.
    std::expected<Overrides, std::string>
    changes(const Account& old, Account& next, const Json& fields, bool create, const CalendarService& service) {
      if (!fields.is_object()
          || !hasOnly(
              fields,
              {wire::type, wire::provider, wire::name, wire::color, wire::username, wire::serverUrl, wire::path,
               wire::calendars}
          )) {
        return std::unexpected(wire::invalidField);
      }
      for (const auto& [key, value] : fields.items()) {
        if (key != wire::calendars && !validString(value)) {
          return std::unexpected(wire::invalidField);
        }
      }
      Overrides edits;
      auto set = [&](const char* key, ConfigOverrideValue value) {
        edits.emplace_back(std::vector<std::string>{"calendar", "account", next.id, key}, std::move(value));
      };
      auto update = [&](const char* key, std::string& target) {
        if (auto it = fields.find(key); it != fields.end()) {
          const auto text = StringUtils::trimView(it->get_ref<const std::string&>());
          if (target != text) {
            target = text;
            set(key, target);
          }
        }
      };
      if (create) {
        update(wire::type, next.type);
        update(wire::provider, next.provider);
        edits.emplace_back(std::vector<std::string>{"calendar", "enabled"}, true);
      } else if (fields.contains(wire::type) || fields.contains(wire::provider)) {
        return std::unexpected(wire::invalidField);
      }
      const bool dav = next.type == wire::caldav;
      const bool subscription = next.type == wire::ics;
      const bool local = next.type == wire::vdir;
      if (!supported(next)
          || (!dav && (fields.contains(wire::provider) || fields.contains(wire::username)))
          || (fields.contains(wire::serverUrl) && !subscription && !(dav && next.provider == wire::custom))
          || (!local && fields.contains(wire::path))
          || (next.type == wire::google && fields.contains(wire::color))
          || (managedEndpoint(old) && (fields.contains(wire::username) || fields.contains(wire::serverUrl)))) {
        return std::unexpected(wire::invalidField);
      }
      update(wire::name, next.displayName);
      update(wire::color, next.color);
      update(wire::username, next.username);
      update(wire::serverUrl, next.serverUrl);
      update(wire::path, next.path);
      Color color;
      if (next.color != old.color
          && !next.color.empty()
          && (next.color.size() != 7 || next.color.front() != '#' || !tryParseHexColor(next.color, color))) {
        return std::unexpected(wire::invalidField);
      }
      if (dav && next.username.empty()) {
        return std::unexpected(wire::invalidField);
      }
      if ((create || next.serverUrl != old.serverUrl)
          && (subscription || next.provider == wire::custom)
          && !validUrl(next.serverUrl, subscription)) {
        return std::unexpected(wire::invalidUrl);
      }
      if (local && (create || next.path != old.path)) {
        const auto dir = next.path.empty() ? defaultVdirPath() : FileUtils::expandUserPath(next.path);
        std::error_code ec;
        if (!dir.is_absolute() || !std::filesystem::is_directory(dir, ec) || ::access(dir.c_str(), R_OK | X_OK) != 0) {
          return std::unexpected(wire::invalidPath);
        }
      }
      const bool replaced = next.path != old.path || next.username != old.username || next.serverUrl != old.serverUrl;
      if (auto it = fields.find(wire::calendars); it != fields.end()) {
        if (subscription || !it->is_array() || ((create || replaced) && !it->empty())) {
          return std::unexpected(wire::invalidSelection);
        }
        const auto sources = service.accountSources(next.id);
        std::vector<std::string> ids;
        for (const auto& item : *it) {
          if (!validString(item)) {
            return std::unexpected(wire::invalidSelection);
          }
          const auto& id = item.get_ref<const std::string&>();
          if (!std::ranges::contains(sources, id, &CalendarSource::id) || std::ranges::contains(ids, id)) {
            return std::unexpected(wire::invalidSelection);
          }
          ids.push_back(id);
        }
        next.calendars = normalizeCalendarSelection(sources, std::move(ids));
      } else if (replaced) {
        next.calendars.clear();
      }
      if (next.calendars != old.calendars) {
        set(wire::calendars, std::move(next.calendars));
      }
      return edits;
    }
  } // namespace

  AccountManager::AccountManager(ConfigService& config, CalendarService& service)
      : m_config(config), m_service(service), m_revision(newToken()) {
    m_config.addReloadCallback([this] {
      if (m_config.lastChange().calendar) {
        m_revision = newToken();
      }
    });
  }

  Json AccountManager::snapshot() const {
    const auto& config = m_config.config();
    auto rows = Json::array();
    for (const auto& account : config.calendar.accounts) {
      using Action = CalendarService::AccountStatus::Action;
      const auto action = m_service.accountStatus(account).action;
      auto sources = Json::array();
      const auto discovered = m_service.accountSources(account.id);
      const auto selected = selectedCalendarSourceIds(discovered, account.calendars);
      for (const auto& source : discovered) {
        sources.push_back(
            {{wire::id, source.id},
             {wire::name, source.name},
             {wire::defaultSelected, source.defaultSelected},
             {wire::selected, std::ranges::contains(selected, source.id)}}
        );
      }
      rows.push_back(
          {{wire::id, account.id},
           {wire::type, account.type},
           {wire::provider, account.provider},
           {wire::name, account.displayName},
           {wire::color, account.color},
           {wire::username, account.username},
           {wire::serverUrl, account.serverUrl},
           {wire::path, account.path},
           {wire::calendars, account.calendars},
           {wire::fileCredentials, account.credentialSource == CalendarCredentialSource::File},
           {wire::managedEndpoint, managedEndpoint(account)},
           {wire::removable, supported(account) && m_config.isOverrideOnlyCalendarAccount(account.id)},
           {wire::status, m_service.accountStatusText(account)},
           {wire::action,
            action == Action::Retry           ? wire::retry
                : action == Action::Reconnect ? wire::reconnect
                                              : wire::edit},
           {wire::connect,
            account.id == m_service.connectingAccountId() ? connectCode(m_service.connectState()) : wire::idle},
           {wire::sources, std::move(sources)}}
      );
    }
    return {
        {wire::enabled, config.calendar.enabled},
        {wire::offline, config.shell.offlineMode},
        {wire::revision, m_revision},
        {wire::accounts, std::move(rows)},
        {wire::operation, m_operation}
    };
  }

  IpcService::Result AccountManager::mutate(const Json& request, bool remove) {
    if (!request.contains(wire::revision)
        || !request.at(wire::revision).is_string()
        || !request.contains(wire::id)
        || !validString(request.at(wire::id))) {
      return std::unexpected(wire::invalidField);
    }
    if (!m_operation.is_null() && m_operation.at(wire::result) == wire::pending) {
      return std::unexpected(wire::busy);
    }
    if (request.at(wire::revision) != m_revision) {
      return std::unexpected(wire::stale);
    }
    const auto& id = request.at(wire::id).get_ref<const std::string&>();
    if (id.empty() || id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != id.npos) {
      return std::unexpected(wire::invalidId);
    }
    const auto& accounts = m_config.config().calendar.accounts;
    const auto it = std::ranges::find(accounts, id, &Account::id);
    const bool pending = m_service.connectState() == ConnectState::Pending;
    auto begin = [&] { m_operation = {{wire::token, newToken()}, {wire::id, id}, {wire::result, wire::pending}}; };
    auto finish = [this, revision = m_revision](Result result) {
      m_operation[wire::result] =
          result == Result::ConfigError && revision != m_revision ? wire::stale : resultCode(result);
    };
    if (remove) {
      if (!hasOnly(request, {"cmd", wire::revision, wire::id})) {
        return std::unexpected(wire::invalidField);
      }
      if (it == accounts.end()) {
        return std::unexpected(wire::invalidId);
      }
      if (!supported(*it) || !m_config.isOverrideOnlyCalendarAccount(id)) {
        return std::unexpected(wire::notRemovable);
      }
      if (it->type == wire::google
          && ((pending && m_service.connectingAccountId() == id) || m_service.accountStatus(*it).phase)) {
        return std::unexpected(wire::busy);
      }
      begin();
      m_service.deleteAccount(
          id,
          [this, id, revision = m_revision] {
            return revision == m_revision
                && m_config.isOverrideOnlyCalendarAccount(id)
                && m_config.clearOverride({"calendar", "account", id});
          },
          std::move(finish)
      );
      return m_operation;
    }
    if (!hasOnly(
            request,
            {"cmd", wire::revision, wire::id, wire::create, wire::connect, wire::fields, wire::password,
             wire::activationToken}
        )
        || !request.contains(wire::create)
        || !request.at(wire::create).is_boolean()
        || !request.contains(wire::connect)
        || !request.at(wire::connect).is_boolean()
        || !request.contains(wire::fields)
        || (request.contains(wire::password) && !validString(request.at(wire::password)))
        || (request.contains(wire::activationToken) && !validString(request.at(wire::activationToken)))) {
      return std::unexpected(wire::invalidField);
    }
    const bool create = request.at(wire::create);
    const bool connect = request.at(wire::connect);
    if (create != (it == accounts.end())) {
      return std::unexpected(create ? wire::duplicateId : wire::invalidId);
    }
    const Account empty{.id = id};
    const auto& old = create ? empty : *it;
    Account next = old;
    auto edits = changes(old, next, request.at(wire::fields), create, m_service);
    if (!edits) {
      return std::unexpected(edits.error());
    }
    const bool dav = next.type == wire::caldav;
    if ((connect && next.type != wire::google)
        || (!connect && request.contains(wire::activationToken))
        || (request.contains(wire::password) && (!dav || next.credentialSource == CalendarCredentialSource::File))) {
      return std::unexpected(wire::invalidField);
    }
    if (connect && m_config.config().shell.offlineMode) {
      return std::unexpected(wire::offline);
    }
    if (connect && (pending || (!create && m_service.accountStatus(old).phase))) {
      return std::unexpected(wire::busy);
    }
    if (dav && (create || old.username != next.username || old.serverUrl != next.serverUrl)) {
      if (!create && m_service.accountStatus(old).phase) {
        return std::unexpected(wire::busy);
      }
      if (!request.contains(wire::password) || request.at(wire::password).get_ref<const std::string&>().empty()) {
        return std::unexpected(wire::missingCredential);
      }
    }
    auto persist = [this, revision = m_revision, changes = std::move(*edits)] {
      return revision == m_revision && (changes.empty() || m_config.setOverrides(changes));
    };
    begin();
    if (dav) {
      m_service.saveCalDavAccount(
          id, next.credentialSource, next.passwordFile, request.value(wire::password, ""), std::move(persist),
          [this, finish = std::move(finish)](Result result) {
            if (result == Result::Success) {
              m_service.requestRefresh();
            }
            finish(result);
          }
      );
    } else if (!persist()) {
      finish(Result::ConfigError);
    } else {
      if (connect) {
        m_service.connectGoogleAccount(id, request.value(wire::activationToken, ""));
      }
      finish(Result::Success);
    }
    return m_operation;
  }

  void AccountManager::registerIpc(IpcService& ipc) {
    ipc.bindRequest(cmd::calendarAccounts, [this](const Json& request) -> IpcService::Result {
      if (request.size() != 1) {
        return std::unexpected(wire::invalidField);
      }
      return snapshot();
    });
    ipc.bindRequest(cmd::calendarSave, [this](const Json& request) { return mutate(request, false); });
    ipc.bindRequest(cmd::calendarRemove, [this](const Json& request) { return mutate(request, true); });
    ipc.bindRequest(cmd::calendarRefresh, [this](const Json& request) -> IpcService::Result {
      if (request.size() != 1) {
        return std::unexpected(wire::invalidField);
      }
      if (!m_config.config().calendar.enabled) {
        return std::unexpected(wire::paused);
      }
      const auto state = m_service.credentialState();
      if (state != CredentialState::Opening && state != CredentialState::Ready) {
        m_service.reopenCredentials();
      }
      m_service.requestRefresh();
      return Json::object();
    });
  }
} // namespace calendar
