#include "app/shell_identity.h"
#include "config/config_service.h"
#include "core/application_identity.h"
#include "ipc/server.h"
#include "pollen-desktop-ipc/client.h"
#include "test_check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

using nlohmann::json;
using pollen::desktop::DesktopIpcServer;

namespace ipc = pollen::desktop::ipc;

namespace {

  struct TempDir {
    std::filesystem::path path;
    TempDir() {
      std::string tmpl = (std::filesystem::temp_directory_path() / "pollen-ipc-XXXXXX").string();
      char* created = ::mkdtemp(tmpl.data());
      TEST_CHECK(created != nullptr);
      path = created;
    }
    ~TempDir() {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  };

  void writeFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << content;
  }

  std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }

  ipc::Deadline soon() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

} // namespace

int main() {
  TempDir tmp;
  const auto configHome = tmp.path / "config";
  const auto stateHome = tmp.path / "state";
  const auto cacheHome = tmp.path / "cache";
  const auto dataHome = tmp.path / "data";
  const auto sysConfigDir = tmp.path / "sys";
  const auto overridesPath = stateHome / "pollen" / "pollen.toml";
  const auto socketPath = (tmp.path / "pollen-desktop.sock").string();

  ::setenv("XDG_CONFIG_HOME", configHome.c_str(), 1);
  ::setenv("XDG_STATE_HOME", stateHome.c_str(), 1);
  ::setenv("XDG_CACHE_HOME", cacheHome.c_str(), 1);
  ::setenv("XDG_DATA_HOME", dataHome.c_str(), 1);
  ::setenv("XDG_CONFIG_DIRS", sysConfigDir.c_str(), 1);

  setApplicationIdentity(shellApplicationIdentity());

  writeFile(
      configHome / "pollen" / "00-base.toml",
      "[theme]\nmode = \"dark\"\nbuiltin = \"Pollen\"\n\n[theme.templates]\nbuiltin_ids = [\"gtk3\", \"qt\"]\n"
  );

  ConfigService config;
  config.forceReload();

  DesktopIpcServer server(
      socketPath,
      DesktopIpcServer::ConfigBackend{
          .dump = [&config] { return config.configDumpJson(); },
          .applyOverrides = [&config](
                                const json& set, const json& unset, bool unsetAll
                            ) { return config.applyOverridesJson(set, unset, unsetAll); },
          .reload = [&config]() -> std::expected<json, std::string> {
            config.forceReload();
            return json{{"effective", config.configDumpJson()["effective"]}};
          },
      },
      []() -> std::expected<json, std::string> {
        return json::array({{{"id", "Pollen"}, {"name", "Pollen"}, {"source", "builtin"}}});
      },
      []() -> std::expected<json, std::string> {
        return json::array({{{"id", "gtk3"}, {"name", "GTK 3"}, {"category", "system"}}});
      },
      [](const std::string& command, const std::string& cwd) -> std::expected<std::string, std::string> {
        return command + "@" + cwd + "\n";
      }
  );

  // Refuse to overwrite an existing regular file (sentinel must survive).
  const auto sentinelPath = tmp.path / "sentinel.txt";
  writeFile(sentinelPath, "keep-me\n");
  DesktopIpcServer sentinelServer(sentinelPath.string(), DesktopIpcServer::ConfigBackend{});
  TEST_CHECK(!sentinelServer.start().has_value());
  TEST_CHECK(std::filesystem::exists(sentinelPath));
  TEST_CHECK(readFile(sentinelPath) == "keep-me\n");

  auto started = server.start();
  TEST_CHECK(started.has_value());

  // Refuse to steal or unlink a live socket owned by another server instance.
  DesktopIpcServer duplicateServer(socketPath, DesktopIpcServer::ConfigBackend{});
  TEST_CHECK(!duplicateServer.start().has_value());
  TEST_CHECK(std::filesystem::exists(socketPath));

  std::atomic<bool> stop{false};
  std::thread loop([&] {
    std::vector<pollfd> pfds;
    while (!stop.load()) {
      pfds.clear();
      server.addPollFds(pfds);
      const int timeout = server.pollTimeoutMs();
      const int waitMs = timeout < 0 ? 20 : std::min(timeout, 20);
      if (poll(pfds.data(), pfds.size(), waitMs) >= 0) {
        server.dispatchPoll(pfds, 0);
      }
    }
  });

  // 0. A stalled client that never sends a newline must not stall a normal query.
  const int stalledFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  TEST_CHECK(stalledFd >= 0);
  sockaddr_un stalledAddr{.sun_family = AF_UNIX};
  std::memcpy(stalledAddr.sun_path, socketPath.data(), socketPath.size());
  TEST_CHECK(::connect(stalledFd, reinterpret_cast<sockaddr*>(&stalledAddr), sizeof(stalledAddr)) == 0);
  const auto fastStart = std::chrono::steady_clock::now();

  // 1. Dump returns base, empty overrides, effective, and overrides_path.
  auto dump = ipc::configDump(socketPath, soon());
  TEST_CHECK(dump.has_value());
  const auto fastElapsed = std::chrono::steady_clock::now() - fastStart;
  TEST_CHECK(fastElapsed < std::chrono::milliseconds(250));
  ::close(stalledFd);
  TEST_CHECK(dump->at("overrides_path") == overridesPath.string());
  TEST_CHECK(dump->at("effective")["theme"]["mode"] == "dark");
  TEST_CHECK(dump->at("overrides").empty());

  // 2. Table keys merge; arrays replace as a unit; persisted to $XDG_STATE_HOME/pollen/pollen.toml.
  auto updated = ipc::configOverrides(
      socketPath, json{{"theme.mode", "light"}, {"theme.templates.builtin_ids", json::array({"umbriel"})}}, json(),
      false, soon()
  );
  TEST_CHECK(updated.has_value());
  TEST_CHECK(updated->at("effective")["theme"]["mode"] == "light");
  TEST_CHECK(updated->at("effective")["theme"]["builtin"] == "Pollen");
  TEST_CHECK(updated->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"umbriel"}));
  TEST_CHECK(std::filesystem::exists(overridesPath));
  const auto savedBeforeInvalid = readFile(overridesPath);

  // 3. Invalid batch is rejected and leaves pollen.toml byte-identical.
  auto invalid = ipc::configOverrides(socketPath, json{{"theme.mode", "purple"}}, json(), false, soon());
  TEST_CHECK(!invalid.has_value());
  TEST_CHECK(readFile(overridesPath) == savedBeforeInvalid);

  // 4. Reload re-reads from disk and keeps valid override.
  auto reloaded = ipc::configReload(socketPath, soon());
  TEST_CHECK(reloaded.has_value());
  TEST_CHECK(reloaded->at("effective")["theme"]["mode"] == "light");

  // 5. Unset restores base value while preserving sibling overrides.
  auto unset = ipc::configOverrides(socketPath, json(), json::array({"theme.mode"}), false, soon());
  TEST_CHECK(unset.has_value());
  TEST_CHECK(unset->at("effective")["theme"]["mode"] == "dark");
  TEST_CHECK(!unset->at("overrides")["theme"].contains("mode"));
  TEST_CHECK(unset->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"umbriel"}));

  // 6. unset_all clears remaining array override and restores base array.
  auto cleared = ipc::configOverrides(socketPath, json(), json(), true, soon());
  TEST_CHECK(cleared.has_value());
  TEST_CHECK(cleared->at("overrides").empty());
  TEST_CHECK(cleared->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"gtk3", "qt"}));

  // 7. Palettes, templates, and runtime actions share the same single socket.
  auto pal = ipc::palettes(socketPath, soon());
  TEST_CHECK(pal.has_value() && pal->size() == 1 && pal->at(0)["id"] == "Pollen");
  auto tpl = ipc::templates(socketPath, soon());
  TEST_CHECK(tpl.has_value() && tpl->size() == 1 && tpl->at(0)["id"] == "gtk3");
  auto act = ipc::action(socketPath, "status", "/tmp", soon());
  TEST_CHECK(act.has_value() && act->at("output") == "status@/tmp\n");

  stop.store(true);
  loop.join();
  server.stop();
  return 0;
}
