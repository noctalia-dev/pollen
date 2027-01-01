#include "calendar_accounts_test.h"

#include "calendar/account_manager.h"
#include "calendar/calendar_discovery_state.h"
#include "calendar/calendar_service.h"
#include "config/config_service.h"
#include "core/deferred_call.h"
#include "ipc/ipc_service.h"
#include "ipc/server.h"
#include "net/http_client.h"
#include "pollen-desktop-ipc/calendar.h"
#include "security/secret_store.h"
#include "security/storage_key_provider.h"
#include "test_check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <map>
#include <mutex>
#include <poll.h>
#include <source_location>
#include <thread>

namespace ipc_test {
  namespace {
    namespace fs = std::filesystem;
    namespace ipc = pollen::desktop::ipc;
    namespace wire = ipc::calendar;
    using nlohmann::json;
    using namespace std::chrono_literals;
    using security::SecretStoreAttributes;
    using security::SecretStoreBackendResult;
    using security::SecretStoreCancellation;
    using security::SecretStoreStatus;

    class MemoryBackend final : public security::SecretStoreBackend {
    public:
      SecretStoreBackendResult probe(SecretStoreCancellation&) override {
        return {.status = SecretStoreStatus::Success};
      }

      SecretStoreBackendResult lookup(const SecretStoreAttributes& attr, SecretStoreCancellation&) override {
        std::scoped_lock lock(m_mutex);
        ++calls;
        const auto found = m_values.find(key(attr));
        if (found == m_values.end()) {
          return {.status = SecretStoreStatus::NotFound};
        }
        return {.status = SecretStoreStatus::Success, .value = calendar::secureBuffer(found->second)};
      }

      SecretStoreBackendResult store(
          const SecretStoreAttributes& attr, std::span<const std::uint8_t> value, const std::string&,
          SecretStoreCancellation&
      ) override {
        std::scoped_lock lock(m_mutex);
        ++calls;
        if (auto status = nextStore.exchange(SecretStoreStatus::Success); status != SecretStoreStatus::Success) {
          return {.status = status};
        }
        m_values[key(attr)].assign(reinterpret_cast<const char*>(value.data()), value.size());
        return {.status = SecretStoreStatus::Success};
      }

      SecretStoreBackendResult erase(const SecretStoreAttributes& attr, SecretStoreCancellation&) override {
        std::scoped_lock lock(m_mutex);
        ++calls;
        if (failErase.exchange(false)) {
          return {.status = SecretStoreStatus::BackendError};
        }
        return {.status = m_values.erase(key(attr)) ? SecretStoreStatus::Success : SecretStoreStatus::NotFound};
      }

      bool contains(const std::string& key, std::string_view value) {
        std::scoped_lock lock(m_mutex);
        const auto it = m_values.find(key);
        return it != m_values.end() && it->second == value;
      }

      void seed(const std::string& key, const std::string& value) {
        std::scoped_lock lock(m_mutex);
        m_values[key] = value;
      }

      std::atomic<int> calls;
      std::atomic<SecretStoreStatus> nextStore{SecretStoreStatus::Success};
      std::atomic<bool> failErase;

    private:
      static std::string key(const SecretStoreAttributes& attr) {
        return attr.scope + '/' + attr.owner + '/' + attr.name;
      }
      std::mutex m_mutex;
      std::map<std::string, std::string> m_values;
    };

    void dispatchDeferred() {
      DeferredCall::drainWakeFd();
      for (auto& callback : DeferredCall::takePending()) {
        callback();
      }
    }

    // Pause completion dispatch for tests that need a second request to arrive during a write or discovery.
    enum class Mode { IpcOnly, Workers };

    struct Fixture {
      pollen::desktop::DesktopIpcServer& server;
      security::SecretStore& secrets;
      CalendarService& service;
      MemoryBackend& backend;
      const fs::path& root;
      const std::string& socket = server.socketPath();
      const fs::path overrides = root / "state/pollen/pollen.toml";
      const fs::path base = root / "config/pollen/03-calendar.toml";
      std::jthread loop;

      void start(Mode mode = Mode::Workers) {
        loop = {};
        loop = std::jthread([this, mode](const std::stop_token& stop) {
          std::vector<pollfd> fds;
          while (!stop.stop_requested()) {
            fds.clear();
            server.addPollFds(fds);
            const auto secretIndex = fds.size();
            if (mode != Mode::IpcOnly) {
              secrets.addPollFds(fds);
              fds.push_back({DeferredCall::wakeFd(), POLLIN, 0});
            }
            const int timeout = server.pollTimeoutMs();
            if (poll(fds.data(), fds.size(), timeout < 0 ? 10 : std::min(timeout, 10)) < 0) {
              continue;
            }
            server.dispatchPoll(fds, 0);
            if (mode != Mode::IpcOnly) {
              secrets.dispatch(fds, secretIndex);
              if (fds.back().revents & POLLIN) {
                dispatchDeferred();
              }
            }
          }
        });
      }

      json snapshot() const {
        auto reply = ipc::calendarAccounts(socket, soon());
        TEST_CHECK(reply);
        return std::move(*reply);
      }

      json account(std::string_view id) const {
        auto rows = snapshot().at(wire::accounts);
        TEST_CHECK(rows.size() == 1 && rows.front().at(wire::id) == id);
        return std::move(rows.front());
      }

      std::string revision() const { return snapshot().at(wire::revision).get<std::string>(); }

      ipc::Reply
      save(std::string_view id, bool create, json fields, const char* password = nullptr, bool connect = false) const {
        json request{
            {wire::revision, revision()},
            {wire::id, id},
            {wire::create, create},
            {wire::fields, std::move(fields)},
            {wire::connect, connect}
        };
        if (password) {
          request[wire::password] = password;
        }
        return ipc::calendarSave(socket, std::move(request), soon());
      }

      ipc::Reply remove(std::string_view id) const { return ipc::calendarRemove(socket, id, revision(), soon()); }

      void finish(
          const ipc::Reply& reply, std::string_view expected = wire::success,
          std::source_location where = std::source_location::current()
      ) const {
        pollen::test::check(reply.has_value(), "Calendar operation accepted", where);
        TEST_CHECK(reply->size() == 3 && !reply->at(wire::token).get_ref<const std::string&>().empty());
        const auto deadline = soon();
        for (;;) {
          auto op = snapshot().at(wire::operation);
          TEST_CHECK(op.at(wire::token) == reply->at(wire::token) && op.at(wire::id) == reply->at(wire::id));
          if (op.at(wire::result) != wire::pending) {
            pollen::test::check(op.at(wire::result) == expected, "Calendar operation returned expected result", where);
            return;
          }
          TEST_CHECK(std::chrono::steady_clock::now() < deadline);
          std::this_thread::sleep_for(1ms);
        }
      }

      void reset() const {
        auto cleared = ipc::configOverrides(socket, nullptr, nullptr, true, soon());
        TEST_CHECK(cleared && cleared->at("overrides").empty());
        TEST_CHECK(snapshot().at(wire::accounts).empty() && !snapshot().at(wire::enabled).get<bool>());
      }
    };

    void rejected(
        const ipc::Reply& reply, std::string_view error, std::source_location where = std::source_location::current()
    ) {
      pollen::test::check(!reply && reply.error() == error, "Calendar request rejected with expected error", where);
    }

    void completeDiscovery() {
      pollfd wake{DeferredCall::wakeFd(), POLLIN, 0};
      TEST_CHECK(poll(&wake, 1, 2000) == 1);
      dispatchDeferred();
    }

    void syncLocal(Fixture& f, std::size_t count) {
      f.loop = {};
      f.service.tick();
      completeDiscovery();
      const auto& data = f.service.snapshot();
      TEST_CHECK(data.valid && data.events.size() == count);
      TEST_CHECK(std::ranges::contains(data.events, "work", &CalendarEvent::title));
      TEST_CHECK(std::ranges::contains(data.events, "home", &CalendarEvent::title) == (count == 2));
      f.start();
    }

    void checkLocal(Fixture& f, ConfigService& config) {
      const auto dir = f.root / "vdir";
      const auto day =
          std::format("{:%Y%m%d}", std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()));
      for (const auto* name : {"work", "home"}) {
        writeFile(
            dir / name / "event.ics",
            std::format(
                "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Pollen//Calendar Test//EN\r\nBEGIN:VEVENT\r\n"
                "UID:{0}@example.org\r\nDTSTAMP:{1}T080000Z\r\nDTSTART:{1}T090000Z\r\nDTEND:{1}T100000Z\r\n"
                "SUMMARY:{0}\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n",
                name, day
            )
        );
      }
      const auto calls = f.backend.calls.load();
      f.start();
      const auto fresh = f.snapshot();
      TEST_CHECK(
          fresh.at(wire::enabled) == false && fresh.at(wire::accounts).empty() && fresh.at(wire::operation).is_null()
      );
      const json local{{wire::type, wire::vdir}, {wire::path, dir.string()}};
      rejected(f.save("work.home", true, local), wire::invalidId);
      rejected(f.save("local", true, {{wire::type, wire::vdir}, {wire::path, 7}}), wire::invalidField);
      rejected(
          f.save("local", true, {{wire::type, wire::vdir}, {wire::path, (dir / "missing").string()}}), wire::invalidPath
      );
      TEST_CHECK(f.snapshot() == fresh);
      TEST_CHECK(ipc::configOverrides(f.socket, {{"shell.offline_mode", true}}, nullptr, false, soon()));
      f.finish(f.save("local", true, local));
      const auto added = f.revision();
      TEST_CHECK(f.snapshot().at(wire::enabled) == true && f.snapshot().at(wire::offline) == true);
      TEST_CHECK(readFile(f.overrides).contains(dir.string()));
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      syncLocal(f, 2);
      const auto row = f.account("local");
      TEST_CHECK(row.at(wire::removable) == true && row.at(wire::path) == dir.string());
      TEST_CHECK(row.at(wire::sources).size() == 2 && f.revision() == added);
      for (const auto& source : row.at(wire::sources)) {
        TEST_CHECK(source.at(wire::selected) == true);
      }
      rejected(f.save("local", true, local), wire::duplicateId);
      rejected(f.save("local", false, {{wire::calendars, {"lost"}}}), wire::invalidSelection);
      rejected(f.save("local", false, {{wire::calendars, {"work", "work"}}}), wire::invalidSelection);
      f.finish(f.save("local", false, {{wire::calendars, {"work"}}}));
      TEST_CHECK(ipc::calendarRefresh(f.socket, soon()));
      syncLocal(f, 1);
      rejected(ipc::calendarRemove(f.socket, "local", added, soon()), wire::stale);
      TEST_CHECK(f.account("local").at(wire::calendars) == json::array({"work"}));
      f.finish(f.save("local", false, {{wire::calendars, json::array()}}));
      syncLocal(f, 2);
      TEST_CHECK(ipc::configOverrides(f.socket, {{"calendar.enabled", false}}, nullptr, false, soon()));
      f.finish(f.save("local", false, {{wire::name, "  Personal  "}}));
      TEST_CHECK(f.account("local").at(wire::name) == "Personal" && f.snapshot().at(wire::enabled) == false);
      rejected(ipc::calendarRefresh(f.socket, soon()), wire::paused);

      // Start discovery, then remove and reuse the ID before allowing the worker's callback to run.
      TEST_CHECK(ipc::configOverrides(f.socket, {{"calendar.enabled", true}}, nullptr, false, soon()));
      f.loop = {};
      f.service.tick();
      TEST_CHECK(f.service.accountStatus(config.config().calendar.accounts.front()).phase);
      f.start(Mode::IpcOnly);
      f.finish(f.remove("local"));
      TEST_CHECK(f.snapshot().at(wire::accounts).empty());
      TEST_CHECK(fs::exists(dir / "work/event.ics") && fs::exists(dir / "home/event.ics"));
      f.finish(f.save("local", true, local));
      f.loop = {};
      completeDiscovery();
      const auto status = f.service.accountStatus(config.config().calendar.accounts.front());
      TEST_CHECK(!status.lastSynced && !status.failure && !status.phase);
      TEST_CHECK(config.stateString("calendar_sync", "local_last_synced").value_or("").empty());
      f.service.syncCachePersistence();
      TEST_CHECK(f.service.snapshot().events.empty());
      f.start();
      TEST_CHECK(f.account("local").at(wire::sources).empty());
      f.finish(f.remove("local"));
      TEST_CHECK(f.backend.calls == calls);
      f.reset();
    }

    void checkSubscriptions(Fixture& f) {
      const auto calls = f.backend.calls.load();
      for (const auto* url : {"file:///etc/passwd", "https://name:password@example.org/events", "webcal://"}) {
        rejected(f.save("feed", true, {{wire::type, wire::ics}, {wire::serverUrl, url}}), wire::invalidUrl);
      }
      const auto* url = "webcal://example.org/events.ics";
      f.finish(f.save("feed", true, {{wire::type, wire::ics}, {wire::serverUrl, url}}));
      TEST_CHECK(f.account("feed").at(wire::serverUrl) == url);
      const auto privateFile = [&] {
        return (fs::status(f.overrides).permissions() & (fs::perms::group_all | fs::perms::others_all))
            == fs::perms::none;
      };
      TEST_CHECK(privateFile());
      TEST_CHECK(ipc::configOverrides(f.socket, {{"theme.mode", "light"}}, nullptr, false, soon()));
      TEST_CHECK(privateFile());
      f.finish(f.remove("feed"));
      TEST_CHECK(f.backend.calls == calls);
      f.reset();
    }

    void checkPasswords(Fixture& f) {
      constexpr auto password = "  sentinel-app-password  ";
      constexpr auto key = "calendar/dav/password";
      const json icloud{
          {wire::type, wire::caldav}, {wire::provider, wire::icloud}, {wire::username, "user@example.org"}
      };
      rejected(
          f.save("dav", true, {{wire::type, wire::caldav}, {wire::provider, wire::icloud}}, password),
          wire::invalidField
      );
      rejected(f.save("dav", true, icloud), wire::missingCredential);
      rejected(
          f.save(
              "dav", true,
              {{wire::type, wire::caldav},
               {wire::provider, wire::custom},
               {wire::username, "user"},
               {wire::serverUrl, "http://example.org"}},
              password
          ),
          wire::invalidUrl
      );
      TEST_CHECK(f.snapshot().at(wire::accounts).empty());
      f.start(Mode::IpcOnly);
      const auto first = f.save("dav", true, icloud, password);
      TEST_CHECK(first && first->at(wire::result) == wire::pending);
      rejected(f.save("dav", true, icloud, password), wire::busy);
      TEST_CHECK(f.snapshot().at(wire::operation) == *first && f.snapshot().at(wire::accounts).empty());
      f.start();
      f.finish(first);
      TEST_CHECK(f.backend.contains(key, password));
      // JSON empty() is false for an empty string. NOLINTNEXTLINE(readability-container-size-empty)
      TEST_CHECK(f.account("dav").at(wire::serverUrl) == "" && f.account("dav").at(wire::provider) == wire::icloud);
      const auto dump = ipc::configDump(f.socket, soon());
      TEST_CHECK(dump && !dump->dump().contains("sentinel-app-password"));
      TEST_CHECK(!f.snapshot().dump().contains("sentinel-app-password"));
      TEST_CHECK(!readFile(f.overrides).contains("sentinel-app-password"));
      TEST_CHECK(!readFile(f.overrides.parent_path() / "state.toml").contains("sentinel-app-password"));
      f.finish(f.save("dav", false, {{wire::name, "Cloud"}}, ""));
      TEST_CHECK(f.backend.contains(key, password));
      rejected(f.save("dav", false, {{wire::provider, wire::custom}}), wire::invalidField);
      rejected(f.save("dav", false, {{wire::username, "other"}}), wire::missingCredential);
      rejected(f.save("dav", false, {{wire::password, password}}), wire::invalidField);
      const auto unchanged = readFile(f.overrides);
      for (auto [status, error] :
           {std::pair{SecretStoreStatus::DeniedOrLocked, wire::locked},
            std::pair{SecretStoreStatus::Cancelled, wire::cancelled}}) {
        f.backend.nextStore = status;
        f.finish(f.save("dav", false, {{wire::name, "Rejected"}}, "new"), error);
        TEST_CHECK(f.backend.contains(key, password) && readFile(f.overrides) == unchanged);
      }
      f.finish(f.save("dav", false, json::object(), "replacement"));
      TEST_CHECK(f.backend.contains(key, "replacement") && readFile(f.overrides) == unchanged);

      // Settings changed elsewhere while the password was being stored.
      f.start(Mode::IpcOnly);
      const auto stale = f.save("dav", false, {{wire::name, "Outdated"}}, "discard");
      TEST_CHECK(stale && stale->at(wire::result) == wire::pending);
      TEST_CHECK(ipc::configOverrides(f.socket, {{"calendar.refresh_minutes", 30}}, nullptr, false, soon()));
      f.start();
      f.finish(stale, wire::stale);
      TEST_CHECK(f.backend.contains(key, "replacement") && f.account("dav").at(wire::name) == "Cloud");
      TEST_CHECK(ipc::configOverrides(f.socket, nullptr, json::array({"calendar.refresh_minutes"}), false, soon()));

      f.backend.failErase = true;
      f.finish(f.remove("dav"), wire::backendError);
      TEST_CHECK(f.backend.contains(key, "replacement") && f.account("dav").at(wire::name) == "Cloud");

      // A failed commit must restore a credential after either replacement or deletion.
      const auto blocker = f.overrides.string() + ".tmp";
      TEST_CHECK(fs::create_directory(blocker));
      f.finish(f.save("dav", false, {{wire::name, "Not saved"}}, "uncommitted"), wire::configError);
      TEST_CHECK(f.backend.contains(key, "replacement"));
      f.finish(f.remove("dav"), wire::configError);
      TEST_CHECK(f.backend.contains(key, "replacement"));
      f.backend.nextStore = SecretStoreStatus::BackendError;
      f.finish(f.remove("dav"), wire::cleanupError);
      TEST_CHECK(!f.backend.contains(key, "replacement"));
      TEST_CHECK(f.account("dav").at(wire::name) == "Cloud" && readFile(f.overrides) == unchanged);
      TEST_CHECK(fs::remove(blocker));
      f.finish(f.remove("dav"));

      const json custom{
          {wire::type, wire::caldav},
          {wire::provider, wire::custom},
          {wire::username, "user"},
          {wire::serverUrl, "https://example.org/dav/"}
      };
      f.finish(f.save("dav", true, custom, password));
      TEST_CHECK(f.account("dav").at(wire::serverUrl) == custom.at(wire::serverUrl));
      rejected(f.save("dav", false, {{wire::serverUrl, "https://other.example.org/"}}), wire::missingCredential);
      f.backend.seed("calendar/dav/refresh-token", "other-kind");
      f.finish(f.remove("dav"));
      TEST_CHECK(!f.backend.contains(key, password) && f.backend.contains("calendar/dav/refresh-token", "other-kind"));
      f.reset();
    }

    void checkGoogle(Fixture& f, ConfigService& config) {
      writeFile(
          f.base, "[shell]\noffline_mode = true\n[calendar]\nenabled = true\n[calendar.account.g]\ntype = 'google'\n"
      );
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      f.loop = {};
      TEST_CHECK(config.setStateString(
          "calendar_discovery", "g_calendars",
          calendar::serializeCalendarSources({{"a", "First", true}, {"b", "Second", false}, {"c", "Third", true}})
      ));
      f.service.tick();
      f.start();
      const auto deadline = soon();
      while (f.account("g").at(wire::action) != wire::reconnect) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
      }
      TEST_CHECK(f.snapshot().at(wire::offline) == true);
      rejected(f.save("g", false, {{wire::name, "Not saved"}}, nullptr, true), wire::offline);
      // JSON empty() is false for an empty string. NOLINTNEXTLINE(readability-container-size-empty)
      TEST_CHECK(f.account("g").at(wire::connect) == wire::idle && f.account("g").at(wire::name) == "");
      const auto sources = f.account("g").at(wire::sources);
      TEST_CHECK(
          sources.size() == 3 && sources[0].at(wire::selected) == true && sources[1].at(wire::selected) == false
      );
      f.finish(f.save("g", false, {{wire::calendars, {"b"}}}));
      const auto filtered = f.account("g").at(wire::sources);
      TEST_CHECK(
          filtered[0].at(wire::selected) == false
          && filtered[1].at(wire::selected) == true
          && filtered[1].at(wire::defaultSelected) == false
      );
      f.finish(f.save("g", false, {{wire::calendars, {"c", "a"}}}));
      TEST_CHECK(f.account("g").at(wire::calendars).empty() && f.account("g").at(wire::sources) == sources);
      f.finish(f.save("g", false, {{wire::calendars, {"b"}}}));
      f.finish(f.save("g", false, {{wire::calendars, json::array()}}));
      TEST_CHECK(f.account("g").at(wire::sources) == sources);
      TEST_CHECK(ipc::configOverrides(f.socket, nullptr, nullptr, true, soon()));
      TEST_CHECK(fs::remove(f.base));
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      f.reset();

      f.finish(f.save("g", true, {{wire::type, wire::google}}));
      f.loop = {};
      f.service.tick();
      f.start(Mode::IpcOnly);
      rejected(f.remove("g"), wire::busy);
      f.start();
      const auto reconnectDeadline = soon();
      while (f.account("g").at(wire::action) != wire::reconnect) {
        TEST_CHECK(std::chrono::steady_clock::now() < reconnectDeadline);
        std::this_thread::sleep_for(1ms);
      }
      f.backend.seed("calendar/g/password", "unrelated");
      f.backend.seed("calendar/g/refresh-token", "token");
      f.finish(f.remove("g"));
      TEST_CHECK(
          f.backend.contains("calendar/g/password", "unrelated")
          && !f.backend.contains("calendar/g/refresh-token", "token")
      );
      f.reset();
    }

    void checkManaged(Fixture& f) {
      const auto credential = f.root / "private-password";
      writeFile(credential, "file-secret\n");
      const auto base = std::format(
          "[calendar.account.office]\ntype = 'caldav'\nprovider = 'custom'\nusername = 'employee'\n"
          "server_url = 'https://example.org/office/'\ncredential_source = 'file'\npassword_file = '{}'\n"
          "client_cert_file = '{}/cert.pem'\nclient_key_file = '{}/key.pem'\ncalendars = ['undiscovered']\n",
          credential.string(), f.root.string(), f.root.string()
      );
      writeFile(f.base, base);
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      const auto calls = f.backend.calls.load();
      const auto original = f.account("office");
      TEST_CHECK(
          original.at(wire::fileCredentials) == true
          && original.at(wire::managedEndpoint) == true
          && original.at(wire::removable) == false
      );
      TEST_CHECK(!original.dump().contains(f.root.string()) && !original.dump().contains("file-secret"));
      f.finish(f.save("office", false, {{wire::name, "Office"}, {wire::color, "#123456"}}));
      TEST_CHECK(f.account("office").at(wire::removable) == false);
      rejected(f.remove("office"), wire::notRemovable);
      for (const auto* key :
           {wire::username, wire::serverUrl, "credential_source", "password_file", "client_cert_file",
            "client_key_file"}) {
        rejected(f.save("office", false, {{key, "https://other.example.org"}}), wire::invalidField);
      }
      rejected(f.save("office", false, json::object(), "new"), wire::invalidField);
      TEST_CHECK(readFile(f.base) == base && readFile(credential) == "file-secret\n");
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      const auto dump = ipc::configDump(f.socket, soon());
      TEST_CHECK(dump);
      const auto& changes = dump->at("overrides").at("calendar").at("account").at("office");
      TEST_CHECK(changes == json{{"name", "Office"}, {"color", "#123456"}});
      TEST_CHECK(f.account("office").at(wire::calendars) == json::array({"undiscovered"}));
      TEST_CHECK(f.backend.calls == calls);
      TEST_CHECK(ipc::configOverrides(f.socket, nullptr, nullptr, true, soon()));
      TEST_CHECK(fs::remove(f.base));
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      f.reset();

      // The same account in the override layer can be removed, but its files still belong to the user.
      TEST_CHECK(
          ipc::configOverrides(f.socket, {{"calendar", dump->at("base").at("calendar")}}, nullptr, false, soon())
      );
      TEST_CHECK(f.account("office").at(wire::removable) == true);
      const auto revision = f.revision();
      writeFile(f.base, base);
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      TEST_CHECK(f.account("office").at(wire::removable) == false && f.revision() != revision);
      rejected(ipc::calendarRemove(f.socket, "office", revision, soon()), wire::stale);
      TEST_CHECK(fs::remove(f.base));
      TEST_CHECK(ipc::configReload(f.socket, soon()));
      f.finish(f.remove("office"));
      TEST_CHECK(f.backend.calls == calls && readFile(credential) == "file-secret\n");
      f.reset();
    }
  } // namespace

  void runWithCalendarAccounts(
      ConfigService& config, IpcService& commands, pollen::desktop::DesktopIpcServer& server, const fs::path& root,
      const std::function<void()>& checkClients
  ) {
    TEST_CHECK(security::initializeSecurityPrimitives());
    auto backend = std::make_unique<MemoryBackend>();
    auto& memory = *backend;
    security::SecretStore secrets(std::move(backend));
    security::StorageKeyProvider keys(secrets);
    keys.configure(StorageKeySource::SecretService, {}, false);
    const auto deadline = soon();
    while (keys.state() == security::StorageKeyState::Opening) {
      std::vector<pollfd> fds;
      secrets.addPollFds(fds);
      TEST_CHECK(std::chrono::steady_clock::now() < deadline && poll(fds.data(), fds.size(), 2000) > 0);
      secrets.dispatch(fds, 0);
    }
    TEST_CHECK(keys.state() == security::StorageKeyState::Ready);
    HttpClient http;
    http.setOfflineMode(true);
    CalendarService service(config, http, secrets, keys);
    service.initialize();
    calendar::AccountManager manager(config, service);
    manager.registerIpc(commands);
    Fixture fixture{server, secrets, service, memory, root};
    checkLocal(fixture, config);
    checkSubscriptions(fixture);
    checkPasswords(fixture);
    checkGoogle(fixture, config);
    checkManaged(fixture);
    fixture.loop = {};
    TEST_CHECK(config.setStateString(
        "calendar_discovery", "schema_local_calendars",
        calendar::serializeCalendarSources({{"work", "Work"}, {"home", "Home"}})
    ));
    fixture.start();
    checkClients();
  }
} // namespace ipc_test
