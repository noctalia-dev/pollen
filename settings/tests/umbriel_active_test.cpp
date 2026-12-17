#include "core/application_identity.h"
#include "i18n/i18n.h"
#include "umbriel-ipc/client.h"
#include "umbriel/store.h"

#include <atomic>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <glib/gstdio.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>

namespace {
  using namespace pollen;
  using nlohmann::json;
  namespace fs = std::filesystem;

  // Serve only the test's own socket. Never discover or query the user's session.
  void serve(const std::stop_token& stop, int fd, const std::atomic<bool>& reloaded) {
    auto active = json::parse(R"({
      "layout":{"gap":19},
      "general":{"mod_key":"Alt"},
      "output":{"DP-1":{"scale":1.5,"workspaces":["Code","Web"]}},
      "input":{"device":[{"name":"Keyboard","layout":"de"}]},
      "window_rule":[{"match":{"app_id":"editor"},"opacity":0.8},
                     {"match":{"app_id":"editor"},"default_floating":true},
                     {"match":{"title":"Saved"}}],
      "scratchpad":[{"name":"notes"}],
      "workspace":[{"output":"DP-1","index":2}],
      "layer_rule":[{"match":{"namespace":"panel"},"custom":true}],
      "keybinds":{"Mod+1":"spawn /nix/store/long-command/bin/tool --flag",
                  "submap[resize],Mod+1":{"action":"window-close","repeat":false},
                  "Ctrl+O":"overview-open","Ctrl+Q":"window-close"}
    })");
    while (!stop.stop_requested()) {
      pollfd descriptor{fd, POLLIN, 0};
      if (poll(&descriptor, 1, 25) <= 0) {
        continue;
      }
      g_autofd int peer = accept4(fd, nullptr, nullptr, SOCK_CLOEXEC);
      assert(peer >= 0);
      std::string line;
      char byte;
      while (recv(peer, &byte, 1, 0) == 1 && byte != '\n') {
        line += byte;
      }
      auto request = json::parse(line);
      assert(request.at("cmd") == "config-get");
      const auto key = request.at("args").at(0).get<std::string>();
      if (reloaded) {
        active["keybinds"]["Ctrl+F8"] = "window-close";
      }
      json response;
      if (active.contains(key)) {
        response["ok"] = {{"value", active[key]}, {"override", false}};
      } else {
        response["err"] = "unknown config key: " + key;
      }
      const auto reply = response.dump() + "\n";
      assert(send(peer, reply.data(), reply.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(reply.size()));
    }
  }

  void check(const fs::path& path, const std::string& socket, std::atomic<bool>& reloaded) {
    Model model;
    umbriel::Store store;
    model.setMonitors({{.name = "DP-1", .width = 1920}, {.name = "HDMI-1", .width = 1200}});
    assert(store.load(model, socket) && store.connected());
    assert(model.get("output.scale") == Value{"150%"});
    assert(model.get("output.workspaces") == Value{"Named"});
    model.selectWorkspaceOutput(1);
    assert(!model.set(setting("output.workspaces.names"), StringList{"Code"}));
    assert(model.get("layout.gap") == Value{19});
    assert(model.changedCount() == 0 && store.save(model) && !fs::exists(path));

    auto& bindings = model.bindings;
    auto conflict = bindings.conflict("Alt+1", {});
    assert(conflict && conflict->contains("Alt + 1") && !conflict->contains("/nix/store"));
    assert(bindings.conflict("Alt+1", "resize"));
    assert(!bindings.conflict("Super+1", {}) && !bindings.conflict("Alt+1", "other"));
    assert(!bindings.save({.trigger = "Alt+1", .action = "window-close"}));
    bindings.remove(0);
    assert(bindings.items().size() == 4 && !bindings.changed());

    auto& rules = model.collections.at("rules");
    assert(rules.entries.size() == 3 && !rules.editable());
    assert(model.get("window_rule[].opacity") == Value{80});
    assert(!rules.move(1) && !rules.remove());
    assert(!model.set(setting("window_rule[].opacity"), 60));
    assert(model.collections.at("layers").entries.front().inherited->size() == 2);
    assert(model.set(setting("layout.gap"), 11) && store.save(model));
    const auto scalar = toml::parse_file(path.string());
    assert(scalar.size() == 1 && scalar["layout"]["gap"] == 11);
    assert(model.resetPage("layout") && model.get("layout.gap") == Value{19} && store.save(model));

    for (const auto& [page, name] :
         std::map<std::string, std::string>{{"devices", "Keyboard"}, {"scratchpads", "notes"}}) {
      auto& group = model.collections.at(page);
      group.add();
      assert(model.set(setting(group.labelKey), name));
      assert(!store.save(model) && group.remove());
    }
    auto& workspaces = model.collections.at("workspace-rules");
    workspaces.add();
    assert(model.set(setting("workspace[].output"), std::string("dp-1")));
    assert(model.set(setting("workspace[].index"), std::optional(2)));
    assert(!store.save(model) && workspaces.remove());

    rules.add();
    assert(!rules.move(-1));
    assert(model.set(setting("window_rule[].match.app_id"), std::string("editor")));
    assert(model.set(setting("window_rule[].opacity"), 80));
    assert(!store.save(model));
    assert(model.set(setting("window_rule[].opacity"), 60) && store.save(model));
    assert(toml::parse_file(path.string())["window_rule"].as_array()->size() == 1);
    assert(model.resetPage("rules") && rules.entries.size() == 3 && store.save(model));
    assert(toml::parse_file(path.string()).empty());

    // A reload between recording and saving must not shadow the new user binding.
    assert(bindings.save({.trigger = "Ctrl+F8", .action = "overview-open"}));
    reloaded = true;
    assert(!store.save(model) && toml::parse_file(path.string()).empty());

    std::ofstream(
        path
    ) << "[keybinds]\n'Ctrl+O'='overview-open'\n'Ctrl+Q'='spawn foot'\n[[window_rule]]\nmatch.title='Saved'\n";
    assert(store.load(model, socket));
    assert(model.bindings.items().size() == 5 && model.bindings.local().size() == 2);
    const auto& merged = model.collections.at("rules");
    assert(merged.entries.size() == 3 && !merged.entries.back().inherited && merged.entries.back().source == 0);
    assert(model.resetPage("shortcuts") && model.bindings.items().size() == 4);
    assert(model.bindings.conflict("Ctrl+Q", {}) && !model.bindings.conflict("Ctrl+O", {}));
    assert(store.save(model) && !toml::parse_file(path.string()).contains("keybinds"));
  }
} // namespace

int main() {
  g_autofree char* home = g_dir_make_tmp("pollen-active-XXXXXX", nullptr);
  assert(home && g_setenv("XDG_CONFIG_HOME", home, true));
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  const auto path = fs::path(home) / "umbriel.sock";
  g_autofd int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  sockaddr_un address{.sun_family = AF_UNIX};
  assert(path.string().size() < sizeof(address.sun_path));
  g_strlcpy(address.sun_path, path.c_str(), sizeof(address.sun_path));
  assert(bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && listen(fd, 4) == 0);
  assert(g_setenv("UMBRIEL_SOCKET", path.c_str(), true) && umbriel::ipc::socketPath() == path.string());
  std::atomic<bool> reloaded = false;
  {
    std::jthread server(serve, fd, std::cref(reloaded));
    check(fs::path(home) / "umbriel" / "settings.toml", path.string(), reloaded);
  }
  fs::remove_all(home);
}
