#include "actions.h"
#include "backends/umbriel/display_preview.h"
#include "backends/umbriel/document.h"
#include "backends/umbriel/rule_targets.h"
#include "catalog/value_codec.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"
#include "schemas.h"
#include "test_check.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace {
  using namespace pollen;
  using umbriel::Json;
  namespace fs = std::filesystem;

  // Script one request per connection. Never connect to the user's compositor.
  class Peer {
  public:
    explicit Peer(const fs::path& home) {
      const auto path = home / "socket";
      TEST_CHECK(g_setenv("UMBRIEL_SOCKET", path.c_str(), true));
      sockaddr_un address{.sun_family = AF_UNIX};
      TEST_CHECK(path.string().size() < sizeof(address.sun_path));
      g_strlcpy(address.sun_path, path.c_str(), sizeof(address.sun_path));
      TEST_CHECK(bind(m_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
      TEST_CHECK(listen(m_fd, 4) == 0);
    }

    ~Peer() { close(m_fd); }

    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    Json request(const Json& reply, std::chrono::milliseconds delay = {}) const {
      pollfd fd{.fd = m_fd, .events = POLLIN};
      TEST_CHECK(poll(&fd, 1, 2000) == 1);
      const int client = accept(m_fd, nullptr, nullptr);
      TEST_CHECK(client >= 0);
      std::string input;
      while (!input.ends_with('\n')) {
        char buffer[4096];
        auto n = read(client, buffer, sizeof(buffer));
        TEST_CHECK(n > 0);
        input.append(buffer, static_cast<std::size_t>(n));
      }
      std::this_thread::sleep_for(delay);
      const auto line = reply.dump() + "\n";
      TEST_CHECK(send(client, line.data(), line.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(line.size()));
      close(client);
      return Json::parse(input);
    }

    void dump() const {
      const auto query = request({{"ok", layers}});
      TEST_CHECK(query.at("cmd") == "config-dump");
    }

    void displayReports() const {
      TEST_CHECK(request({{"ok", outputs}}).at("cmd") == "outputs");
      TEST_CHECK(request(color).at("cmd") == "color");
      TEST_CHECK(request(tearing).at("cmd") == "tearing");
    }

    umbriel::Result load(umbriel::Store& store, Model& model) const {
      std::jthread server([this] {
        dump();
        const auto& path = lookup(layers, "overrides_path");
        if (path.is_string() && !path.get_ref<const std::string&>().empty()) {
          const auto query = request({{"ok", outputs}});
          TEST_CHECK(query.at("cmd") == "outputs");
        }
      });
      return store.load(model);
    }

    Json save(umbriel::Store& store, Model& model, bool reject = false) const {
      Json edit;
      std::jthread server([&] {
        dump();
        edit = request(reject ? Json{{"err", "invalid override"}} : Json{{"ok", layers}});
      });
      const auto result = store.save(model);
      server.join();
      TEST_CHECK(result.has_value() != reject);
      TEST_CHECK(edit.at("cmd") == "config-overrides" && !edit.contains("unset_all"));
      return edit;
    }

    Json outputs = Json::array();
    Json color = {{"err", "unknown command: color"}};
    Json tearing = {{"err", "unknown command: tearing"}};
    Json layers = {
        {"base", Json::object()},
        {"overrides", Json::object()},
        {"effective", Json::object()},
        {"runtime_overrides", Json::object()},
        {"overrides_path", "/session/overrides.toml"}
    };

  private:
    int m_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  };

  void disabled(Peer& peer) {
    Model model;
    umbriel::Store store;
    peer.layers["overrides_path"] = nullptr;
    peer.layers["effective"] = {{"layout", {{"gap", 15}}}, {"keybinds", {{"Mod+Q", "spawn private-app"}}}};
    TEST_CHECK(peer.load(store, model) && !store.writable());
    TEST_CHECK(
        umbriel::ruleTargets(store.writableSocket(), "rules").empty()
        && umbriel::ruleTargets(store.writableSocket(), "layers").empty()
    );
    TEST_CHECK(model.keybinds.items().empty() && model.get("layout.gap") == Value{15});
    TEST_CHECK(page("keybinds").umbrielFields() == UmbrielFields::Some);
    const auto hits = search("parent_folder", {}, store.writable());
    TEST_CHECK(std::ranges::any_of(hits, [](const auto& hit) { return hit.settingId == "keybinds.parent_folder"; }));
    TEST_CHECK(page("startup").umbrielFields() == UmbrielFields::All);
    TEST_CHECK(search("autostart", {}, store.writable()).empty());
    for (const auto& [id, group] : model.collections) {
      TEST_CHECK(page(id).umbrielFields() == UmbrielFields::All);
    }
    TEST_CHECK(page("profile").umbrielFields() == UmbrielFields::None);
    const std::vector<Keybind> entries{{.trigger = "Mod+Q", .action = "spawn private-app"}};
    TEST_CHECK(!search("private-app", entries).empty());
    TEST_CHECK(search("private-app", entries, store.writable()).empty());
    TEST_CHECK(!search("shortcuts", model.keybinds.items(), store.writable()).empty());
    TEST_CHECK(model.set(setting("layout.gap"), 12) && !store.save(model));
    peer.layers["overrides_path"] = "";
    TEST_CHECK(!peer.load(store, model) && !store.writable());
    peer.layers.erase("overrides_path");
    TEST_CHECK(!peer.load(store, model) && !store.writable());
    TEST_CHECK(model.get("layout.gap") == Value{12});
    peer.layers["overrides_path"] = "/session/overrides.toml";
    peer.layers["base"]["keybinds"]["Mod+Q"]["repeat"] = 42;
    TEST_CHECK(!peer.load(store, model) && !store.writable());
    peer.layers["base"].clear();
    peer.layers["effective"].clear();
  }

  // Values are read against Umbriel's own defaults and limits, so nothing loads without them. The next load asks again.
  void schema(Peer& peer) {
    Model model;
    umbriel::Store store;
    const auto load = [&](const Json& reply) {
      std::jthread server([&] {
        peer.dump();
        TEST_CHECK(peer.request(reply).at("cmd") == "config-schema");
      });
      return store.load(model);
    };
    peer.layers["overrides_path"] = nullptr;
    TEST_CHECK(!load({{"err", "unknown command: config-schema"}}) && !umbriel::schemaLoaded());
    auto options = umbrielSchema();
    const auto gap = std::ranges::find(options, "layout.gap", [](const Json& row) { return row.at("path"); });
    (*gap)["max"] = 33;
    TEST_CHECK(load({{"ok", options}}) && umbriel::schemaLoaded());
    TEST_CHECK(setting("layout.gap").maximum == 33 && !model.set(setting("layout.gap"), 34));
    // Unset touchpad options follow the device, which Settings has to say instead of guessing.
    const auto pad = std::ranges::find(options, "input.touchpad.tap", [](const Json& row) { return row.at("path"); });
    TEST_CHECK(!std::ranges::contains(umbriel::applySchema(options), "input.touchpad.tap"));
    pad->erase("default");
    TEST_CHECK(std::ranges::contains(umbriel::applySchema(options), "input.touchpad.tap"));
    loadSchemas();
  }

  // An older Umbriel cannot list its actions. The next load asks again, and a loaded list is kept.
  void actionList(Peer& peer) {
    Model model;
    umbriel::Store store;
    peer.layers["base"]["keybinds"] = {{"Print", "screenshot-region"}, {"Mod+T", "window-teleport"}};
    const auto load = [&](const Json& reply) {
      std::jthread server([&] {
        peer.dump();
        TEST_CHECK(peer.request({{"ok", peer.outputs}}).at("cmd") == "outputs");
        TEST_CHECK(peer.request(reply).at("cmd") == "actions");
      });
      TEST_CHECK(store.load(model) && store.writable() && model.keybinds.items().size() == 2);
    };
    const Keybind moved{.trigger = "Mod+S", .action = "screenshot-region"};
    for (const auto& reply : {Json{{"err", "unknown command: actions"}}, Json{{"ok", {{{"name", 42}}}}}}) {
      load(reply);
      TEST_CHECK(!actionsLoaded() && model.keybinds.validate(moved));
      TEST_CHECK(scratchpadTarget("scratchpad-toggle Music") == "Music" && !scratchpadTarget("window-close"));
    }
    auto list = Json::array();
    for (const auto& action : umbrielActions()) {
      list.push_back(
          {{"name", action.name},
           {"arguments", action.arguments},
           {"summary", action.description},
           {"group", action.group}}
      );
    }
    list.push_back({{"name", "window-teleport"}, {"arguments", ""}, {"summary", "Beam it up"}, {"group", "Windows"}});
    load({{"ok", list}});
    TEST_CHECK(actionsLoaded() && !model.keybinds.validate(moved));
    TEST_CHECK(
        actionLabel("screenshot-region") == "Capture a region" && actionLabel("window-teleport") == "Beam it up"
    );
    TEST_CHECK(findAction("spawn pollen-msg replay-save"));
    TEST_CHECK(peer.load(store, model));
    peer.layers["base"].clear();
  }

  void ruleTargets(Peer& peer) {
    Model model;
    umbriel::Store store;
    TEST_CHECK(peer.load(store, model) && store.writable());
    std::jthread server([&] {
      const auto windows = Json::parse(R"([{"app_id":"z.app"},{"app_id":"a"},{"app_id":"a"},{"app_id":""},{}])");
      TEST_CHECK(peer.request({{"ok", windows}}).at("cmd") == "windows");
      const auto layers = Json::parse(R"([{"namespace":"bar"},{"namespace":"bar"},{"namespace":42},null])");
      TEST_CHECK(peer.request({{"ok", layers}}).at("cmd") == "layers");
      TEST_CHECK(peer.request({{"ok", Json::object()}}).at("cmd") == "layers");
    });
    TEST_CHECK(umbriel::ruleTargets(store.writableSocket(), "rules") == (StringList{"a", "z.app"}));
    TEST_CHECK(umbriel::ruleTargets(store.writableSocket(), "layers") == StringList{"bar"});
    TEST_CHECK(umbriel::ruleTargets(store.writableSocket(), "layers").empty() && store.writable());
  }

  void roundTrip(Peer& peer) {
    Model model;
    umbriel::Store store;
    peer.layers["base"]["layout"]["gap"] = 7;
    peer.layers["base"]["input"]["keyboard"]["layout"] = "us,de";
    peer.layers["overrides"]["layout"]["gap"] = 10;
    peer.layers["runtime_overrides"]["layout"]["gap"] = 20;
    peer.layers["effective"]["layout"]["gap"] = 20;
    TEST_CHECK(peer.load(store, model) && store.writable() && store.hasRuntimeOverrides());
    TEST_CHECK(model.get("layout.gap") == Value{10});
    TEST_CHECK(model.get("input.keyboard.layout") == Value{"us,de"});
    TEST_CHECK(store.save(model));
    TEST_CHECK(model.set(setting("layout.gap"), 14));
    TEST_CHECK(model.set(setting("input.mouse.sensitivity"), -30));
    peer.layers["overrides"]["layout"]["mode"] = "dwindle";
    const auto rejected = peer.save(store, model, true);
    TEST_CHECK(model.state.find("layout.gap")->pending());
    const auto edit = peer.save(store, model);
    TEST_CHECK(edit == rejected && edit.at("unset").empty());
    TEST_CHECK((edit.at("set") == Json{{"layout.gap", 14}, {"input.mouse.sensitivity", -0.3}}));
    TEST_CHECK(!model.state.find("layout.gap")->pending());
    peer.layers["overrides"]["layout"]["gap"] = 14;
    TEST_CHECK(model.state.reset("layout.gap") && model.get("layout.gap") == Value{7});
    const auto reset = peer.save(store, model);
    TEST_CHECK(reset.at("unset") == Json::array({"layout.gap"}) && reset.at("set").empty());
    TEST_CHECK(model.set(setting("layout.gap"), 11));
    peer.layers["overrides"]["layout"]["gap"] = 9;
    std::jthread server([&] { peer.dump(); });
    TEST_CHECK(!store.save(model) && model.state.find("layout.gap")->pending());
    server.join();
    for (const auto* key : {"base", "overrides", "runtime_overrides", "effective"}) {
      peer.layers[key].clear();
    }
  }

  // Some touchpads scroll naturally by default, so an unset option is not "No".
  void deviceDefaults(Peer& peer) {
    Model model;
    umbriel::Store store;
    const auto& field = setting("input.touchpad.natural_scroll");
    TEST_CHECK(peer.load(store, model) && model.get(field) == Value{"Device default"});
    TEST_CHECK(model.set(field, std::string("No")));
    TEST_CHECK((peer.save(store, model).at("set") == Json{{field.id, false}}));
    peer.layers["overrides"]["input"]["touchpad"]["natural_scroll"] = false;
    TEST_CHECK(model.set(field, std::string("Device default")));
    TEST_CHECK(peer.save(store, model).at("unset") == Json::array({field.id}));
    peer.layers["overrides"].clear();
  }

  void startupOverrides(Peer& peer) {
    Model model;
    umbriel::Store store;
    const auto& field = setting(kAutostart);
    TEST_CHECK(std::ranges::contains(search("startup applications"), field.id, &SearchHit::settingId));
    const StringList base = {"first", "second"};
    const StringList saved = {"first", "echo 'value with spaces'", "first"};
    peer.layers["base"]["general"]["autostart"] = base;
    peer.layers["base"]["events"]["lid_close"] = "lock";
    peer.layers["overrides"]["general"]["autostart"] = saved;
    peer.layers["runtime_overrides"]["general"]["autostart"] = {"temporary"};
    peer.layers["effective"]["general"]["autostart"] = {"temporary"};
    TEST_CHECK(peer.load(store, model) && store.writable());
    TEST_CHECK(model.get(field) == Value{saved});
    const StringList edited = {
        saved[1], saved[0], saved[2], "gio launch '/apps/My App.desktop'", "  echo \"$HOME\"\ntrue  "
    };
    TEST_CHECK(model.set(field, edited));
    const auto edit = peer.save(store, model);
    TEST_CHECK((edit.at("set") == Json{{field.id, edited}}) && edit.at("unset").empty());
    peer.layers["overrides"]["general"]["autostart"] = edited;

    // Clearing the list masks the base commands. Only reset should reveal them again.
    TEST_CHECK(model.set(field, StringList{}));
    const auto clear = peer.save(store, model);
    TEST_CHECK((clear.at("set") == Json{{field.id, Json::array()}}) && clear.at("unset").empty());
    peer.layers["overrides"]["general"]["autostart"] = Json::array();
    TEST_CHECK(peer.load(store, model) && model.get(field) == Value{StringList{}});
    TEST_CHECK(model.resetPage("startup") && model.get(field) == Value{base});
    const auto reset = peer.save(store, model);
    TEST_CHECK(reset.at("unset") == Json::array({field.id}) && reset.at("set").empty());
    TEST_CHECK(model.get("events.lid_close") == Value{"lock"});
    for (const auto* key : {"base", "overrides", "runtime_overrides", "effective"}) {
      peer.layers[key].clear();
    }
  }

  void refresh(Peer& peer) {
    Model model;
    umbriel::Store store;
    const auto refresh = [&] {
      std::jthread server([&] {
        peer.dump();
        if (peer.layers["overrides_path"].is_string()) {
          TEST_CHECK(peer.request({{"ok", peer.outputs}}).at("cmd") == "outputs");
        }
      });
      auto snapshot = umbriel::Store::read();
      TEST_CHECK(snapshot);
      auto result = store.refresh(model, std::move(*snapshot));
      TEST_CHECK(result);
      return *result;
    };
    peer.outputs = Json::parse(R"([{"name":"DP-1"},{"name":"DP-2"}])");
    peer.layers["base"]["appearance"]["title_bar"]["button_position"] = "right";
    TEST_CHECK(peer.load(store, model) && !refresh());
    TEST_CHECK(model.get("appearance.title_bar.button_position") == Value{"Right"});
    model.selectDisplay(1);
    model.selectWorkspaceOutput(1);
    peer.outputs[0]["focused"] = true;
    TEST_CHECK(!refresh());
    peer.layers["overrides"]["appearance"]["title_bar"]["button_position"] = "left";
    TEST_CHECK(model.set(setting("layout.gap"), 14));
    TEST_CHECK(!refresh() && model.get("layout.gap") == Value{14});
    TEST_CHECK(model.state.reset("layout.gap"));
    model.editRule("rules", {});
    TEST_CHECK(!refresh() && model.ruleDraft);
    model.ruleDraft.reset();
    TEST_CHECK(refresh() && model.get("appearance.title_bar.button_position") == Value{"Left"});
    TEST_CHECK(model.selectedDisplay() == 1 && model.workspaceOutput() == 1);
    peer.outputs.erase(0);
    TEST_CHECK(refresh() && model.selectedDisplay() == 0 && model.outputNames() == StringList{"DP-2"});
    peer.outputs.push_back({{"name", "DP-3"}});
    TEST_CHECK(model.set(setting("output.scale"), 125));
    TEST_CHECK(!refresh() && model.displayDirty());
    model.discardDisplayDraft();
    TEST_CHECK(refresh() && model.monitors().size() == 2);
    peer.outputs[0]["enabled"] = false;
    TEST_CHECK(refresh() && model.selectedDisplay() == 1 && model.workspaceOutput() == 0);
    std::swap(peer.outputs[0], peer.outputs[1]);
    TEST_CHECK(refresh() && model.selectedDisplay() == 0 && model.workspaceOutput() == 1);
    peer.outputs.clear();
    TEST_CHECK(refresh() && model.monitors().empty());
    peer.layers["overrides_path"] = nullptr;
    TEST_CHECK(refresh() && !store.writable());
    peer.layers["overrides_path"] = "/session/overrides.toml";
    peer.layers["base"].clear();
    peer.layers["overrides"].clear();
    TEST_CHECK(refresh() && store.writable());
  }

  void scrollFactors(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& base = peer.layers["base"];
    auto& saved = peer.layers["overrides"];
    base["input"]["mouse"]["scroll_factor"] = 1.5;
    saved["input"]["touchpad"]["scroll_factor"] = 0.755;
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.get("input.mouse.scroll_factor.vertical") == Value{150});
    TEST_CHECK(model.get("input.touchpad.scroll_factor.horizontal") == Value{76});
    TEST_CHECK(store.save(model));
    TEST_CHECK(model.set(setting("input.mouse.scroll_factor.vertical"), 130));
    TEST_CHECK(model.set(setting("input.touchpad.scroll_factor.horizontal"), 110));
    const auto edit = peer.save(store, model);
    TEST_CHECK(edit.at("set").at("input.mouse.scroll_factor.horizontal") == 1.5);
    TEST_CHECK(edit.at("set").at("input.mouse.scroll_factor.vertical") == 1.3);
    const auto& pad = edit.at("set").at("input.touchpad.scroll_factor");
    TEST_CHECK(pad.at("vertical") == 0.755 && pad.at("horizontal") == 1.1);
    saved.clear();
    base.clear();
  }

  void animationCurves(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& base = peer.layers["base"];
    auto& saved = peer.layers["overrides"];
    base = Json::parse(R"({
      "animation": {
        "beziers": {"CustomFlow": [0.2, 0.9, 0.4, 1.0]},
        "curve": "CustomFlow"
      },
      "keybinds": {"Mod+Q": "window-close"}
    })");
    saved["animation"]["springs"]["SoftSpring"] = {{"damping", 0.8}, {"stiffness", 125}};
    saved["animation"]["curve"] = "SoftSpring";
    TEST_CHECK(peer.load(store, model) && store.writable());
    TEST_CHECK(model.animationCurves == StringList({"CustomFlow", "SoftSpring"}));
    TEST_CHECK(model.get("animation.curve") == Value{"SoftSpring"});
    TEST_CHECK(model.keybinds.items().size() == 1 && store.save(model));
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+Q", .action = "spawn kitty"}, 0));
    const auto edit = peer.save(store, model);
    TEST_CHECK((edit.at("set") == Json{{"keybinds.\"Mod+Q\"", "spawn kitty"}}));
    TEST_CHECK(edit.at("unset").empty());
    TEST_CHECK(model.state.reset("animation.curve"));
    TEST_CHECK(model.get("animation.curve") == Value{"CustomFlow"});
    const auto change = peer.save(store, model);
    TEST_CHECK(change.at("set").empty() && change.at("unset") == Json::array({"animation.curve"}));
    base.clear();
    saved.clear();
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.get("animation.curve") == Value{"Default"});
    TEST_CHECK(model.set(setting("animation.curve"), std::string("Ease out")));
    TEST_CHECK((peer.save(store, model).at("set") == Json{{"animation.curve", "easeout"}}));
    saved["animation"]["curve"] = "easeout";
    TEST_CHECK(peer.load(store, model) && model.get("animation.curve") == Value{"Ease out"});
    TEST_CHECK(model.set(setting("animation.curve"), std::string("Default")));
    TEST_CHECK(peer.save(store, model).at("unset") == Json::array({"animation.curve"}));
    base.clear();
    saved.clear();
  }

  void unsupportedField(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& saved = peer.layers["overrides"];
    saved["layout"]["mode"] = "future-layout";
    TEST_CHECK(peer.load(store, model) && store.writable());
    TEST_CHECK(!model.state.find("layout.mode")->supported);
    TEST_CHECK(!model.set(setting("layout.mode"), std::string("Dwindle")));
    TEST_CHECK(model.resetPage("layout"));
    TEST_CHECK(model.set(setting("layout.gap"), 12));
    const auto edit = peer.save(store, model);
    TEST_CHECK((edit.at("set") == Json{{"layout.gap", 12}}));
    TEST_CHECK(edit.at("unset").empty());
    saved.clear();
    TEST_CHECK(peer.load(store, model) && model.state.find("layout.mode")->supported);
  }

  void keybindOptions(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& saved = peer.layers["overrides"];
    TEST_CHECK(peer.load(store, model));
    const auto spread = findAction("overview-toggle")->toggle().value();
    const auto open = findAction("overview-open")->toggle().value();
    const auto confirm = findAction("session-quit")->toggle().value();
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+O", .action = spread.command(true)}));
    TEST_CHECK(
        model.keybinds.save({.trigger = "Mod+Shift+O", .action = "window-close", .release = open.command(true)})
    );
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+Q", .action = confirm.command(false)}));
    const auto* saveReplay = findAction("spawn pollen-msg replay-save");
    TEST_CHECK(saveReplay);
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+F8", .action = saveReplay->name, .repeat = false}));
    const auto edit = peer.save(store, model);
    const auto& changes = edit.at("set");
    TEST_CHECK(changes.at(R"(keybinds."Mod+O")") == "overview-toggle spread");
    TEST_CHECK(changes.at(R"(keybinds."Mod+Shift+O")").at("release") == "overview-open spread");
    TEST_CHECK(changes.at(R"(keybinds."Mod+Q")") == "session-quit skip-confirmation");
    const auto& replay = changes.at(R"(keybinds."Mod+F8")");
    TEST_CHECK(replay.at("action") == "spawn pollen-msg replay-save" && replay.at("repeat") == false);
    saved["keybinds"]["Mod+F8"] = replay;
    saved["keybinds"]["Mod+O"] = changes.at(R"(keybinds."Mod+O")");
    saved["keybinds"]["Mod+Shift+O"] = changes.at(R"(keybinds."Mod+Shift+O")");
    saved["keybinds"]["Mod+Q"] = changes.at(R"(keybinds."Mod+Q")");
    TEST_CHECK(peer.load(store, model));
    const auto& items = model.keybinds.items();
    const auto index = [&](std::string_view key) {
      const auto it = std::ranges::find(items, key, &Keybind::trigger);
      TEST_CHECK(it != items.end());
      return static_cast<std::size_t>(it - items.begin());
    };
    const auto& keybind = items.at(index("Mod+O"));
    TEST_CHECK(keybindActionLabel(items.at(index("Mod+F8"))) == "Save replay clip");
    TEST_CHECK(keybindActionLabel(keybind) == "Toggle spread overview" && keybindMatches(keybind, "spread"));
    TEST_CHECK(spread.checked(keybind.action) == true);
    TEST_CHECK(confirm.checked(items.at(index("Mod+Q")).action) == false);
    TEST_CHECK(open.checked(items.at(index("Mod+Shift+O")).release) == true);
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+O", .action = spread.command(false)}, index("Mod+O")));
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+Q", .action = confirm.command(true)}, index("Mod+Q")));
    const auto reset = peer.save(store, model);
    TEST_CHECK(reset.at("set").size() == 2);
    TEST_CHECK(reset.at("set").at(R"(keybinds."Mod+O")") == "overview-toggle");
    TEST_CHECK(reset.at("set").at(R"(keybinds."Mod+Q")") == "session-quit");
    saved.clear();
  }

  void keybindsAndRules(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& base = peer.layers["base"];
    auto& saved = peer.layers["overrides"];
    base["keybinds"]["Mod+Space"] = "spawn launcher";
    base["keybinds"]["submap[nav],Mod+Space"] = "window-close";
    base["window_rule"] = Json::array({{{"blur", true}, {"extra", "one"}}, {{"opacity", 0.75}, {"extra", "two"}}});
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.keybinds.items().size() == 2);
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+Space", .action = "spawn kitty"}, 0));
    const auto edit = peer.save(store, model);
    TEST_CHECK((edit.at("set") == Json{{"keybinds.\"Mod+Space\"", "spawn kitty"}}));
    saved["keybinds"]["Mod+Space"] = "spawn kitty";
    TEST_CHECK(peer.load(store, model) && model.keybinds.items().size() == 2);
    TEST_CHECK(model.keybinds.save({.trigger = "Mod+Return", .action = "spawn kitty"}, 0));
    const auto move = peer.save(store, model);
    TEST_CHECK(
        (move.at("set") == Json{{"keybinds.\"Mod+Space\"", "unbind"}, {"keybinds.\"Mod+Return\"", "spawn kitty"}})
    );
    saved["keybinds"] = {{"Mod+Return", "spawn kitty"}, {"Mod+Space", "unbind"}};
    TEST_CHECK(peer.load(store, model) && model.keybinds.items().size() == 2);
    TEST_CHECK(model.keybinds.items()[1].context == "nav");
    TEST_CHECK(model.restoreKeybind(1));
    auto& rules = model.collections.at("rules");
    model.editRule("rules", 0);
    TEST_CHECK(model.set(setting("window_rule[].match.app_id"), std::string("^firefox$")));
    TEST_CHECK(model.applyRule() && rules.move(1));
    auto batch = peer.save(store, model);
    TEST_CHECK(batch.at("set").at("keybinds.\"submap[nav],Mod+Space\"") == "unbind");
    const auto& rows = batch.at("set").at("window_rule");
    TEST_CHECK(rows.size() == 2 && rows[0]["extra"] == "two" && rows[1]["match"]["app_id"] == "^firefox$");
    saved["keybinds"]["submap[nav],Mod+Space"] = "unbind";
    saved["window_rule"] = rows;
    TEST_CHECK(rules.remove() && rules.remove());
    auto empty = peer.save(store, model);
    TEST_CHECK(empty.at("set").at("window_rule") == Json::array());
    saved["window_rule"] = Json::array();
    TEST_CHECK(peer.load(store, model) && model.collections.at("rules").entries.empty());
    TEST_CHECK(model.resetPage("rules") && model.resetPage("keybinds"));
    const auto reset = peer.save(store, model);
    TEST_CHECK(reset.at("set").empty() && reset.at("unset").size() == 4);
    TEST_CHECK(model.collections.at("rules").entries.size() == 2);
    TEST_CHECK(model.keybinds.items().size() == 2 && !model.keybinds.changed());
    base.clear();
    saved.clear();
  }

  void editCatalog(Model& model) {
    for (const auto& field : settings()) {
      if (field.storage != Storage::Compositor) {
        continue;
      }
      auto value = field.initial;
      if (field.control == Control::Choice) {
        value = field.choices.back();
      }
      if (field.control == Control::Toggle) {
        value = !std::get<bool>(value);
      }
      if (field.id == kAutostart) {
        value = StringList{"example"};
      }
      if (field.source == ChoiceSource::Outputs) {
        value = "HDMI-A-1";
      }
      TEST_CHECK(model.set(field, value));
    }
  }

  void declaredCodecs() {
    const auto& layout = setting("input.keyboard.layout");
    TEST_CHECK(configValue(layout, std::string("dvorak")) == ConfigValue{std::string("dvorak")});
    TEST_CHECK(displayValue(layout, std::string("dvorak")) == Value{std::string("dvorak")});
    TEST_CHECK(
        configValue(setting("hot_corners.top_left.action"), std::string("Window overview"))
        == ConfigValue{std::string("overview-open spread")}
    );
    const auto& corner = setting("hot_corners.bottom_right.action");
    TEST_CHECK(
        configValue(corner, std::string("Calendar"))
        == ConfigValue{std::string("spawn pollen-msg panel-toggle control-center calendar")}
    );
    const std::string custom = "spawn pollen-msg screenshot-region";
    TEST_CHECK(displayValue(corner, custom) == Value{custom});
    TEST_CHECK(configValue(corner, custom) == ConfigValue{custom});
  }

  void catalogRoundTrip(Peer& peer) {
    Model model;
    umbriel::Store store;
    TEST_CHECK(peer.load(store, model));
    editCatalog(model);
    const auto edit = peer.save(store, model);
    auto& doc = peer.layers["overrides"];
    for (const auto& [id, value] : edit.at("set").items()) {
      patch(doc, id, value);
    }
    Model reopened;
    TEST_CHECK(peer.load(store, reopened));
    for (const auto& field : settings()) {
      if (field.storage != Storage::Compositor) {
        continue;
      }
      TEST_CHECK(model.get(field) == reopened.get(field));
      TEST_CHECK(reopened.state.find(field.id)->savedOverride == model.state.find(field.id)->overrideValue);
    }
    TEST_CHECK(doc["input"]["keyboard"]["layout"] == "gb");
    TEST_CHECK(doc["appearance"]["title_bar"]["buttons"][0] == "minimize");
    for (const auto& field : settings()) {
      if (field.storage == Storage::Compositor) {
        TEST_CHECK(reopened.state.reset(field.id));
      }
    }
    const auto reset = peer.save(store, reopened);
    TEST_CHECK(reset.at("unset").size() == edit.at("set").size());
    doc.clear();
  }

  void outputs(Peer& peer) {
    Model model;
    model.setMonitors(
        {{.name = "DP-4", .width = 1920, .height = 1080, .modes = {{"1920 × 1080", "60 Hz"}}},
         {.name = "HDMI.1", .width = 1200, .height = 900}}
    );
    umbriel::Store store;
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.set(setting("output.scale"), 150));
    TEST_CHECK(model.set(setting("output.mode"), std::string("1920 × 1080")));
    TEST_CHECK(model.set(setting("output.refresh"), std::string("60 Hz")));
    TEST_CHECK(model.moveDisplay(0, {32, -720}) && model.beginDisplayPreview());
    model.selectWorkspaceOutput(1);
    TEST_CHECK(model.set(setting("output.min_workspaces"), 3));
    const auto preview = peer.save(store, model);
    TEST_CHECK((preview.at("set") == Json{{R"(output."HDMI.1".min_workspaces)", 3}}));
    peer.layers["overrides"]["output"]["HDMI.1"]["min_workspaces"] = 3;
    TEST_CHECK(model.set(setting("output.workspaces"), std::string("Named")));
    TEST_CHECK(!model.set(setting("output.workspaces.names"), StringList{"Files", "Files"}));
    TEST_CHECK(model.set(setting("output.workspaces.names"), StringList{"Files", "Code"}));
    model.keepDisplays();
    const auto commit = peer.save(store, model);
    TEST_CHECK(commit.at("unset") == Json::array({R"(output."HDMI.1".min_workspaces)"}));
    const auto& edits = commit.at("set");
    TEST_CHECK(edits.at(R"(output."HDMI.1".workspaces)")[0] == "Files");
    TEST_CHECK(edits.at("output.DP-4.position") == Json::array({32, -720}));
    TEST_CHECK(edits.at(R"(output."HDMI.1".position)") == Json::array({1280, 0}));
    TEST_CHECK(edits.at("output.DP-4.mode") == "1920x1080@60");
    TEST_CHECK(edits.at("output.DP-4.scale") == 1.5);

    // Neither a missing position on a sibling nor a disconnected output should flatten the two layers.
    peer.layers["base"]["output"]["DP-4"] = {{"position", {-1920, 80}}, {"mode", "1920x1080"}};
    peer.layers["overrides"]["output"] = {
        {"HDMI.1", {{"position", {0, 110}}}}, {"unplugged", {{"position", {1200, 0}}}}
    };
    TEST_CHECK(peer.load(store, model));
    auto layout = model.displayLayout();
    TEST_CHECK((layout[0].position == DisplayPosition{-1920, 80}));
    TEST_CHECK((layout[1].position == DisplayPosition{0, 110}));
    TEST_CHECK(model.moveDisplay(1, {-1920, -820}) && model.beginDisplayPreview());
    model.keepDisplays();
    const auto moved = peer.save(store, model);
    TEST_CHECK((moved.at("set") == Json{{R"(output."HDMI.1".position)", {-1920, -820}}}));
    TEST_CHECK(moved.at("unset").empty());

    peer.layers["base"]["output"]["DP-4"] = {{"min_workspaces", 2}};
    TEST_CHECK(peer.load(store, model));
    model.selectWorkspaceOutput(0);
    for (const auto* mode : {"Fixed count", "Named", "Global"}) {
      TEST_CHECK(!model.set(setting("output.workspaces"), std::string(mode)));
    }
    TEST_CHECK(model.set(setting("output.min_workspaces"), 4));
  }

  void liveDisplays(Peer& peer) {
    Model model;
    umbriel::Store store;
    peer.outputs = Json::parse(R"([
      {"name":"DP-1","config_name":"Panel ABC 123","enabled":true,
       "position":{"x":0,"y":0},"logical_size":{"width":1920,"height":1080},"scale":1.0,
       "transform":"normal","modes":[
         {"width":1920,"height":1080,"refresh_mhz":60000,"current":true},
         {"width":2560,"height":1440,"refresh_mhz":359979},
         {"width":2560,"height":1440,"refresh_mhz":119880}]},
      {"name":"DP-2","enabled":true,"modes":[{"width":1920,"height":1080,"refresh_mhz":164917,"current":true}]},
      {"name":"HDMI-A-1","enabled":false,"modes":[]}
    ])");
    peer.layers["base"]["output"] = {
        {"DP-1", {{"mode", "1280x720"}}},
        {"Panel abc 123", {{"mode", "2560x1440@359.979"}, {"position", {0, 0}}, {"workspaces", 9}}},
        {"dp-2", {{"position", {2560, 0}}, {"workspaces", "dynamic"}}}
    };
    peer.layers["overrides"]["output"] = {{"Panel abc 123", {{"scale", 1.25}}}};
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.monitors().size() == 3 && model.displayLayout().size() == 2);
    TEST_CHECK(model.get("output.mode") == Value{"2560 × 1440"});
    TEST_CHECK(model.get("output.refresh") == Value{"359.979 Hz"});
    TEST_CHECK(model.get("output.scale") == Value{125} && model.displayLayout()[0].width == 2048);
    TEST_CHECK(model.get("output.workspaces.count") == Value{9});
    TEST_CHECK((model.displayChoices(setting("output.refresh")) == StringList{"359.979 Hz", "119.88 Hz"}));
    TEST_CHECK(!model.set(setting("output.refresh"), std::string("144 Hz")));
    TEST_CHECK(model.set(setting("output.refresh"), std::string("119.88 Hz")));
    model.selectDisplay(1);
    TEST_CHECK(model.get("output.refresh") == Value{"164.917 Hz"});
    TEST_CHECK(model.displayLayout()[1].position.x == 2560);
    TEST_CHECK(model.moveDisplay(1, {2048, 0}));
    TEST_CHECK(model.beginDisplayPreview());
    model.keepDisplays();
    const auto commit = peer.save(store, model);
    TEST_CHECK(
        (commit.at("set")
         == Json{{R"(output."Panel abc 123".mode)", "2560x1440@119.88"}, {"output.dp-2.position", {2048, 0}}})
    );
    TEST_CHECK(commit.at("unset").empty());
    peer.layers["overrides"]["output"]["Panel abc 123"]["mode"] = "2560x1440@119.88";
    peer.layers["overrides"]["output"]["dp-2"]["position"] = {2048, 0};
    TEST_CHECK(peer.load(store, model));
    TEST_CHECK(model.get("output.refresh") == Value{"119.88 Hz"});
    TEST_CHECK(model.resetPage("displays") && model.displayDirty());
    TEST_CHECK(model.get("output.refresh") == Value{"359.979 Hz"});
    TEST_CHECK(model.displayLayout()[1].position.x == 2560);
    TEST_CHECK(model.beginDisplayPreview());
    model.keepDisplays();
    const auto reset = peer.save(store, model);
    TEST_CHECK(reset.at("set").empty());
    TEST_CHECK(
        reset.at("unset")
        == Json::array({R"(output."Panel abc 123".mode)", R"(output."Panel abc 123".scale)", "output.dp-2.position"})
    );
  }

  void displayPreview(Peer& peer) {
    using Error = umbriel::DisplayPreview::Error;
    Model model;
    umbriel::Store store;
    auto& session = store.displays;
    peer.outputs = Json::parse(R"([
      {"name":"DP-1","enabled":true,"scale":1.0,"position":{"x":0,"y":0},"logical_size":{"width":3072,"height":1728}},
      {"name":"HDMI-A-1","enabled":true,"position":{"x":3072,"y":0},"logical_size":{"width":1920,"height":1080}}
    ])");
    auto& runtime = peer.layers["runtime_overrides"];
    auto& saved = peer.layers["overrides"];
    runtime["layout"]["gap"] = 9;
    peer.layers["base"] = Json::object();
    saved = Json::object();
    TEST_CHECK(peer.load(store, model));

    const auto inventory = [&] {
      peer.dump();
      peer.displayReports();
    };
    const auto reject = [&](Error error, Json reply = nullptr) {
      std::jthread server([&] {
        inventory();
        if (!reply.is_null()) {
          TEST_CHECK(peer.request(reply).at("cmd") == "output-preview");
        }
      });
      TEST_CHECK(session.begin(model) == std::unexpected(error));
      TEST_CHECK(!session.active() && !model.displayPreviewing() && model.displayDirty());
      TEST_CHECK(session.cancel());
    };
    const auto preview = [&](int id, const Json& set, const Json& unset = Json::array()) {
      std::jthread server([&] {
        inventory();
        auto request = peer.request({{"ok", {{"id", id}, {"timeout_ms", 12500}}}});
        TEST_CHECK((request == Json{{"cmd", "output-preview"}, {"set", set}, {"unset", unset}}));
      });
      TEST_CHECK(session.begin(model) == std::chrono::milliseconds(12500));
      TEST_CHECK(model.displayPreviewing() && !store.save(model));
    };
    const auto confirm = [&](int id) {
      std::jthread server([&] {
        TEST_CHECK((peer.request({{"ok", nullptr}}) == Json{{"cmd", "output-confirm"}, {"id", id}}));
        inventory();
      });
      TEST_CHECK(session.keep(model) && !model.displayDirty() && !model.displayPreviewing());
      TEST_CHECK(session.cancel());
    };

    // A rejected mode stays editable. Retrying a slow modeset must still obtain the ID needed to revert it.
    const auto original = model.displays();
    TEST_CHECK(model.set(setting("output.bit_depth"), std::string("10 bit")));
    reject(Error::Rejected, {{"err", "failed to apply the output preview"}});
    TEST_CHECK(model.displays() == original && model.get("output.bit_depth") == Value{"10 bit"});
    {
      std::jthread server([&] {
        inventory();
        const auto request =
            peer.request({{"ok", {{"id", 40}, {"timeout_ms", 15000}}}}, std::chrono::milliseconds(1200));
        TEST_CHECK(request.at("cmd") == "output-preview");
        TEST_CHECK((request.at("set") == Json{{"output.DP-1.bit_depth", 10}}));
        TEST_CHECK((peer.request({{"ok", nullptr}}) == Json{{"cmd", "output-revert"}, {"id", 40}}));
      });
      TEST_CHECK(session.begin(model) == std::chrono::seconds(15));
      TEST_CHECK(session.active() && model.displayPreviewing() && model.displays() == original);
      model.revertDisplays();
      TEST_CHECK(session.cancel() && !session.active() && !model.displayDirty());
      TEST_CHECK(model.get("output.bit_depth") == Value{"8 bit"} && saved.empty());
    }

    TEST_CHECK(model.set(setting("output.scale"), 113));
    runtime["output"]["DP-1"]["scale"] = 1.2;
    reject(Error::RuntimeConflict);
    runtime.erase("output");
    peer.outputs[0]["scale"] = 1.5;
    reject(Error::Outdated);
    peer.outputs[0]["scale"] = 1.0;
    reject(Error::Unsupported, {{"err", "unknown command: output-preview"}});
    reject(Error::Busy, {{"err", "an output preview is already active"}});
    reject(Error::NoDisplay, {{"err", "at least one display must remain on"}});
    reject(Error::RollbackFailed, {{"err", "failed to restore the previous output layout"}});
    reject(Error::Failed, {{"err", "bad mode"}});
    reject(Error::Failed, {{"ok", {{"id", 1}, {"timeout_ms", -1}}}});
    const auto& scanout = setting("output.direct_scanout");
    const auto& tearing = setting("output.tearing");
    TEST_CHECK(model.get(scanout) == Value{true} && model.get(tearing) == Value{false});
    TEST_CHECK(model.set(scanout, false) && model.set(tearing, true));
    preview(41, {{"output.DP-1.scale", 1.13}, {"output.DP-1.direct_scanout", false}, {"output.DP-1.tearing", true}});
    {
      std::jthread server([&] {
        TEST_CHECK((peer.request({{"ok", nullptr}}) == Json{{"cmd", "output-revert"}, {"id", 41}}));
      });
      model.revertDisplays();
      TEST_CHECK(session.cancel());
    }
    TEST_CHECK(saved.empty() && runtime.at("layout").at("gap") == 9);
    TEST_CHECK(model.get("output.scale") == Value{100});
    TEST_CHECK(model.get(scanout) == Value{true} && model.get(tearing) == Value{false});

    // A failed automatic rollback must reach Settings even when its timer fires second.
    TEST_CHECK(model.set(setting("output.scale"), 150));
    preview(51, {{"output.DP-1.scale", 1.5}});
    {
      std::jthread server([&] {
        const auto request = peer.request({{"err", "failed to restore the previous output layout"}});
        TEST_CHECK((request == Json{{"cmd", "output-revert"}, {"id", 51}}));
      });
      model.revertDisplays();
      TEST_CHECK(!session.cancel() && !session.active() && !model.displayPreviewing());
    }

    // Drag the second screen left, keep it, then immediately put it back on the right.
    model.selectDisplay(1);
    TEST_CHECK(model.moveDisplay(1, {-1920, 0}));
    preview(42, {{"output.DP-1.position", {0, 0}}, {"output.HDMI-A-1.position", {-1920, 0}}});
    saved["output"]["DP-1"]["position"] = {0, 0};
    saved["output"]["HDMI-A-1"]["position"] = {-1920, 0};
    peer.outputs[1]["position"]["x"] = -1920;
    confirm(42);
    TEST_CHECK(model.selectedDisplay() == 1 && model.monitors()[1].position->x == -1920);
    TEST_CHECK(model.moveDisplay(1, {3072, 1}));
    preview(43, {{"output.HDMI-A-1.position", {3072, 1}}});
    saved["output"]["HDMI-A-1"]["position"] = {3072, 1};
    peer.outputs[1]["position"] = {{"x", 3072}, {"y", 1}};
    confirm(43);

    TEST_CHECK(model.resetPage("displays"));
    preview(44, Json::object(), {"output.DP-1.position", "output.HDMI-A-1.position"});
    // An expired or hotplug-cancelled preview must never save or remove a newer one.
    {
      std::jthread server([&] {
        const Json expired{{"err", "unknown output preview"}};
        TEST_CHECK((peer.request(expired) == Json{{"cmd", "output-confirm"}, {"id", 44}}));
        TEST_CHECK((peer.request(expired) == Json{{"cmd", "output-revert"}, {"id", 44}}));
      });
      TEST_CHECK(!session.keep(model));
      model.revertDisplays();
      TEST_CHECK(session.cancel());
    }
    TEST_CHECK(model.displayLayout()[1].position.y == 1);

    // A disabled connector stays in the inventory, even when it has no logical size.
    model.selectDisplay(1);
    TEST_CHECK(model.set(setting("output.enabled"), false));
    TEST_CHECK(model.selectedDisplay() == 0 && !model.displayEnabled(1));
    preview(45, {{"output.HDMI-A-1.enabled", false}});
    TEST_CHECK(!model.setDisplayEnabled(1, true));
    saved["output"]["HDMI-A-1"]["enabled"] = false;
    peer.outputs[1]["enabled"] = false;
    peer.outputs[1]["logical_size"] = {{"width", 0}, {"height", 0}};
    confirm(45);
    TEST_CHECK(model.monitors().size() == 2 && model.displayLayout().size() == 1);
    TEST_CHECK(model.selectedDisplay() == 0 && !model.canDisableDisplay(0));
    TEST_CHECK(model.setDisplayEnabled(1, true) && model.selectedDisplay() == 1);
    preview(46, {{"output.HDMI-A-1.enabled", true}});
    saved["output"]["HDMI-A-1"]["enabled"] = true;
    peer.outputs[1]["enabled"] = true;
    peer.outputs[1]["logical_size"] = {{"width", 1920}, {"height", 1080}};
    confirm(46);
    TEST_CHECK(model.selectedDisplay() == 1 && model.displayLayout().size() == 2);

    // Override the second screen's handwritten policy, then reset it without touching the first.
    peer.layers["base"]["output"]["HDMI-A-1"] = {{"direct_scanout", false}, {"tearing", true}};
    saved = Json::object();
    TEST_CHECK(peer.load(store, model));
    model.selectDisplay(1);
    TEST_CHECK(model.get(scanout) == Value{false} && model.get(tearing) == Value{true});
    TEST_CHECK(model.set(scanout, true) && model.set(scanout, false) && !model.displayDirty());
    TEST_CHECK(model.set(scanout, true) && model.set(tearing, false));
    preview(47, {{"output.HDMI-A-1.direct_scanout", true}, {"output.HDMI-A-1.tearing", false}});
    saved["output"]["HDMI-A-1"] = {{"direct_scanout", true}, {"tearing", false}};
    confirm(47);
    TEST_CHECK(model.get(scanout) == Value{true} && model.get(tearing) == Value{false});
    TEST_CHECK(model.resetPage("displays"));
    TEST_CHECK(model.get(scanout) == Value{false} && model.get(tearing) == Value{true});
    preview(48, Json::object(), {"output.HDMI-A-1.direct_scanout", "output.HDMI-A-1.tearing"});
    saved = Json::object();
    confirm(48);

    // Scale changes use the same timed preview as modes and positions, even between button steps.
    const auto& scale = setting("output.scale");
    TEST_CHECK(model.set(scale, 135));
    preview(49, {{"output.HDMI-A-1.scale", 1.35}});
    saved["output"]["HDMI-A-1"]["scale"] = 1.35;
    peer.outputs[1]["scale"] = 1.35;
    confirm(49);
    TEST_CHECK(model.get(scale) == Value{135});
    TEST_CHECK(model.resetPage("displays") && model.get(scale) == Value{100});
    preview(50, Json::object(), {"output.HDMI-A-1.scale"});
    saved = Json::object();
    peer.outputs[1]["scale"] = 1.0;
    confirm(50);
  }

  void preciseScale(Peer& peer) {
    Model model;
    umbriel::Store store;
    const auto& scale = setting("output.scale");
    peer.outputs = Json::parse(R"([{"name":"DP-1","enabled":true,"scale":1.33333,
      "modes":[{"width":1920,"height":1080,"refresh_mhz":60000,"current":true}]}])");
    peer.layers["base"] = Json::parse(R"({"output":{"DP-1":{"scale":1.1}}})");
    peer.layers["overrides"] = Json::parse(R"({"output":{"DP-1":{"scale":1.33333}}})");
    TEST_CHECK(peer.load(store, model) && model.get(scale) == Value{133});
    TEST_CHECK(model.set(setting("output.transform"), std::string("Rotate 90°")));
    const auto layout = model.displayLayout();
    TEST_CHECK(layout[0].width == 810 && layout[0].height == 1440);
    auto doc = peer.layers.at("overrides");
    TEST_CHECK(umbriel::writeOutputs(model, model.displayDraft(), doc));
    TEST_CHECK(doc.at("output").at("DP-1").at("scale") == 1.33333);
    TEST_CHECK(model.resetPage("displays") && model.get(scale) == Value{110});
    TEST_CHECK(model.set(scale, 137));
    TEST_CHECK(umbriel::writeOutputs(model, model.displayDraft(), doc));
    TEST_CHECK(doc.at("output").at("DP-1").at("scale") == 1.37);
  }

  void displayFeedback(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& preview = store.displays;
    peer.layers["base"] = Json::parse(R"({"output":{
      "DP-1":{"hdr":"auto","vrr":"fullscreen","bit_depth":10,"tearing":true},
      "DP-2":{"hdr":"on"}
    }})");
    peer.layers["overrides"] = Json::object();
    peer.outputs = Json::parse(R"([
      {"name":"DP-1","enabled":true,"logical_size":{"width":1280,"height":720},
       "adaptive_sync":false,"direct_scanout":{"active":false,"reason":"no_candidate"}},
      {"name":"DP-2","enabled":true,"logical_size":{"width":1280,"height":720},"adaptive_sync":null}
    ])");
    peer.color = Json::parse(R"({"ok":{"outputs":[
      {"name":"DP-2","enabled":true,"hdr_requested":true,"hdr_active":false,"fallback_reason":"display does not advertise PQ"},
      {"name":"DP-1","enabled":true,"hdr_requested":false,"hdr_active":false,"fallback_reason":"",
       "bit_depth":10,"bit_depth_active":true,"bit_depth_fallback_reason":""}
    ]}})");
    peer.tearing = Json::parse(R"({"ok":{"outputs":[
      {"name":"DP-1","allowed":true,"requested":false,"last_commit_tearing":false,"fallback_reason":""}
    ]}})");
    const auto refresh = [&] {
      std::jthread server([&] {
        peer.dump();
        peer.displayReports();
      });
      auto snapshot = umbriel::Store::read(true);
      TEST_CHECK(snapshot);
      if (store.writable()) {
        TEST_CHECK(store.matchesDisplays(*snapshot));
      }
      TEST_CHECK(store.refresh(model, std::move(*snapshot)) == true);
    };
    const auto hint = [&](std::string_view field) {
      return umbriel::displayHint(store.feedback(), model, setting(field));
    };
    refresh();
    TEST_CHECK(hint("output.hdr").empty() && hint("output.vrr").empty());
    TEST_CHECK(hint("output.direct_scanout").empty() && hint("output.tearing").empty());
    model.selectDisplay(1);
    TEST_CHECK(hint("output.hdr") == "settings.displays.hdr-display" && hint("output.vrr").empty());
    TEST_CHECK(model.set(setting("output.hdr"), std::string("Off")) && hint("output.hdr").empty());
    model.discardDisplayDraft();

    // Only the newly failing output belongs in the confirmation, even with an unrelated fallback already active.
    model.selectDisplay(0);
    TEST_CHECK(model.set(setting("output.hdr"), std::string("On")));
    {
      std::jthread server([&] {
        peer.dump();
        peer.displayReports();
        const auto request = peer.request({{"ok", {{"id", 49}, {"timeout_ms", 15000}}}});
        TEST_CHECK(request.at("cmd") == "output-preview" && request.at("set").at("output.DP-1.hdr") == "on");
      });
      TEST_CHECK(preview.begin(model));
    }
    auto& color = peer.color["ok"]["outputs"][1];
    color["hdr_requested"] = true;
    color["fallback_reason"] = "renderer lacks FP16 output transform";
    {
      std::jthread server([&] { peer.displayReports(); });
      const auto feedback = preview.feedback(model);
      TEST_CHECK(feedback == (umbriel::DisplayFeedback{{"DP-1", "output.hdr", "settings.displays.hdr-renderer"}}));
    }
    peer.layers["overrides"]["output"]["DP-1"]["hdr"] = "on";
    {
      std::jthread server([&] {
        TEST_CHECK(peer.request({{"ok", nullptr}}).at("cmd") == "output-confirm");
        peer.dump();
        peer.displayReports();
      });
      TEST_CHECK(preview.keep(model));
    }
    TEST_CHECK(hint("output.hdr") == "settings.displays.hdr-renderer");
    color["hdr_active"] = true;
    color["bit_depth_active"] = false;
    color["bit_depth_fallback_reason"] = "10-bit SDR commit rejected by backend";
    refresh();
    TEST_CHECK(hint("output.hdr").empty() && hint("output.bit_depth").empty());
    color["hdr_active"] = false;
    color["fallback_reason"] = "new backend error";
    peer.outputs[0]["direct_scanout"]["reason"] = "rejected";
    peer.outputs[0]["adaptive_sync"] = nullptr;
    auto& tearing = peer.tearing["ok"]["outputs"][0];
    tearing["requested"] = true;
    tearing["fallback_reason"] = "backend rejected async page flip";
    refresh();
    TEST_CHECK(hint("output.hdr") == "settings.displays.hdr-fallback");
    TEST_CHECK(hint("output.bit_depth") == "settings.displays.depth-fallback");
    TEST_CHECK(hint("output.vrr") == "settings.displays.vrr-unreported");
    TEST_CHECK(hint("output.direct_scanout") == "settings.displays.scanout-rejected");
    TEST_CHECK(hint("output.tearing") == "settings.displays.tearing-rejected");
    peer.color = {{"ok", {{"outputs", "bad data"}}}};
    peer.tearing = {{"err", "unknown command: tearing"}};
    refresh();
    TEST_CHECK(hint("output.hdr").empty() && hint("output.tearing").empty() && store.writable());
  }
} // namespace

int main(int argc, char** argv) {
  g_autofree char* home = g_dir_make_tmp("pollen-settings-XXXXXX", nullptr);
  TEST_CHECK(home);
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadDesktopSchema();
  Peer peer(home);
  if (argc == 2) {
    loadSchemas();
    loadActions(umbrielActions());
    Model model;
    umbriel::Store store;
    peer.layers = Json::parse(std::ifstream(argv[1]));
    std::vector<Monitor> monitors;
    for (const auto& [name, output] : atPath(peer.layers, "base.output").items()) {
      monitors.push_back({.name = name});
    }
    model.setMonitors(std::move(monitors));
    if (auto result = peer.load(store, model); !result) {
      g_printerr("%s\n", result.error().c_str());
      return 1;
    }
    g_print(
        "Loaded %zu shortcuts, %zu window rules and %zu displays.\n", model.keybinds.items().size(),
        model.collections.at("rules").entries.size(), model.monitors().size()
    );
    TEST_CHECK(!store.writable() || store.save(model));
  } else {
    schema(peer);
    disabled(peer);
    actionList(peer);
    ruleTargets(peer);
    roundTrip(peer);
    deviceDefaults(peer);
    startupOverrides(peer);
    refresh(peer);
    scrollFactors(peer);
    animationCurves(peer);
    unsupportedField(peer);
    keybindOptions(peer);
    keybindsAndRules(peer);
    declaredCodecs();
    catalogRoundTrip(peer);
    outputs(peer);
    liveDisplays(peer);
    displayPreview(peer);
    preciseScale(peer);
    displayFeedback(peer);
  }
  fs::remove_all(home);
}
