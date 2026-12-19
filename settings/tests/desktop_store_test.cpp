#include "backends/desktop/store.h"
#include "catalog/catalog.h"
#include "model/model.h"

#include <atomic>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

using nlohmann::json;
using pollen::Model;
using pollen::setting;
using pollen::desktop::Store;

namespace {

  struct MockDesktopServer {
    std::filesystem::path dir;
    std::string socketPath;
    int listenFd = -1;
    std::atomic<bool> stop{false};
    std::thread worker;
    json base{{"theme", {{"builtin", "Pollen"}, {"pure_black_dark", false}}}};
    json overrides = json::object();

    MockDesktopServer() {
      std::string tmpl = (std::filesystem::temp_directory_path() / "pollen-ds-XXXXXX").string();
      char* created = ::mkdtemp(tmpl.data());
      assert(created != nullptr);
      dir = created;
      socketPath = (dir / "pollen-desktop.sock").string();

      listenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      assert(listenFd >= 0);
      sockaddr_un addr{.sun_family = AF_UNIX};
      assert(socketPath.size() < sizeof(addr.sun_path));
      std::memcpy(addr.sun_path, socketPath.data(), socketPath.size());
      assert(::bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
      assert(::listen(listenFd, 8) == 0);

      worker = std::thread([this] { run(); });
    }

    ~MockDesktopServer() {
      stop.store(true);
      if (worker.joinable()) {
        worker.join();
      }
      if (listenFd >= 0) {
        ::close(listenFd);
      }
      std::error_code ec;
      std::filesystem::remove_all(dir, ec);
    }

    json effective() const {
      json out = base;
      if (overrides.contains("theme")) {
        for (const auto& [k, v] : overrides["theme"].items()) {
          out["theme"][k] = v;
        }
      }
      return out;
    }

    json handle(const json& req) {
      const auto& cmd = req.at("cmd").get_ref<const std::string&>();
      if (cmd == "config-dump") {
        return {
            {"ok",
             {{"base", base},
              {"overrides", overrides},
              {"effective", effective()},
              {"overrides_path", (dir / "pollen.toml").string()}}}
        };
      }
      if (cmd == "config-overrides") {
        if (req.contains("set") && req["set"].is_object()) {
          for (const auto& [k, v] : req["set"].items()) {
            if (k.starts_with("theme.")) {
              overrides["theme"][k.substr(6)] = v;
            }
          }
        }
        if (req.contains("unset") && req["unset"].is_array()) {
          for (const auto& entry : req["unset"]) {
            const auto k = entry.get<std::string>();
            if (k.starts_with("theme.") && overrides.contains("theme")) {
              overrides["theme"].erase(k.substr(6));
              if (overrides["theme"].empty()) {
                overrides.erase("theme");
              }
            }
          }
        }
        return {
            {"ok",
             {{"base", base},
              {"overrides", overrides},
              {"effective", effective()},
              {"overrides_path", (dir / "pollen.toml").string()}}}
        };
      }
      return {{"err", "unknown cmd"}};
    }

    void run() {
      while (!stop.load()) {
        pollfd pfd{listenFd, POLLIN, 0};
        if (::poll(&pfd, 1, 20) <= 0 || (pfd.revents & POLLIN) == 0) {
          continue;
        }
        const int fd = ::accept4(listenFd, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) {
          continue;
        }
        std::string buf;
        char chunk[4096];
        while (buf.find('\n') == std::string::npos) {
          const auto n = ::read(fd, chunk, sizeof(chunk));
          if (n <= 0) {
            break;
          }
          buf.append(chunk, static_cast<std::size_t>(n));
        }
        if (const auto nl = buf.find('\n'); nl != std::string::npos) {
          const auto req = json::parse(buf.substr(0, nl));
          const auto reply = handle(req).dump() + "\n";
          (void)::write(fd, reply.data(), reply.size());
        }
        ::close(fd);
      }
    }
  };

} // namespace

int main() {
  MockDesktopServer server;
  server.overrides["theme"]["pure_black_dark"] = true;

  Store store(server.socketPath);
  Model model;

  // 1. Load pulls effective values and tracks existing overrides.
  assert(store.load(model).has_value());
  assert(std::get<std::string>(model.get("theme.builtin")) == "Pollen");
  assert(std::get<bool>(model.get("theme.pure_black_dark")) == true);

  // 2. Saving a changed value writes an override.
  assert(model.set(setting("theme.templates.enable_builtin_templates"), false));
  assert(store.save(model, "theme.templates.enable_builtin_templates").has_value());
  assert(server.overrides["theme"]["templates.enable_builtin_templates"] == false);

  // 3. Reloading into a fresh model reads back the persisted override.
  Model reloaded;
  assert(store.load(reloaded).has_value());
  assert(std::get<bool>(reloaded.get("theme.pure_black_dark")) == true);

  // 4. Reverting back to default sends unset and clears the override.
  assert(model.set(setting("theme.pure_black_dark"), false));
  assert(store.save(model, "theme.pure_black_dark").has_value());
  assert(!server.overrides.contains("theme") || !server.overrides["theme"].contains("pure_black_dark"));

  return 0;
}
