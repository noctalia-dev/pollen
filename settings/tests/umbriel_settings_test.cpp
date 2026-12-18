#include "backends/umbriel/document.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <cassert>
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
      assert(g_setenv("UMBRIEL_SOCKET", path.c_str(), true));
      sockaddr_un address{.sun_family = AF_UNIX};
      assert(path.string().size() < sizeof(address.sun_path));
      g_strlcpy(address.sun_path, path.c_str(), sizeof(address.sun_path));
      assert(bind(m_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
      assert(listen(m_fd, 4) == 0);
    }

    ~Peer() { close(m_fd); }

    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    Json request(const Json& reply) const {
      pollfd fd{.fd = m_fd, .events = POLLIN};
      assert(poll(&fd, 1, 2000) == 1);
      const int client = accept(m_fd, nullptr, nullptr);
      assert(client >= 0);
      std::string input;
      while (!input.ends_with('\n')) {
        char buffer[4096];
        auto n = read(client, buffer, sizeof(buffer));
        assert(n > 0);
        input.append(buffer, static_cast<std::size_t>(n));
      }
      const auto line = reply.dump() + "\n";
      assert(write(client, line.data(), line.size()) == static_cast<ssize_t>(line.size()));
      close(client);
      return Json::parse(input);
    }

    void dump() const {
      const auto query = request({{"ok", layers}});
      assert(query.at("cmd") == "config-dump");
    }

    umbriel::Result load(umbriel::Store& store, Model& model) const {
      std::jthread server([this] {
        dump();
        const auto& path = umbriel::lookup(layers, "overrides_path");
        if (path.is_string() && !path.get_ref<const std::string&>().empty()) {
          const auto query = request({{"ok", outputs}});
          assert(query.at("cmd") == "outputs");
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
      assert(result.has_value() != reject);
      assert(edit.at("cmd") == "config-overrides" && !edit.contains("unset_all"));
      return edit;
    }

    Json outputs = Json::array();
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
    assert(peer.load(store, model) && !store.writable());
    assert(store.ruleTargets("rules").empty() && store.ruleTargets("layers").empty());
    assert(model.bindings.items().empty() && model.get("layout.gap") == Value{15});
    assert(page("shortcuts").umbrielFields() == UmbrielFields::All);
    for (const auto& [id, group] : model.collections) {
      assert(page(id).umbrielFields() == UmbrielFields::All);
    }
    assert(page("startup").umbrielFields() == UmbrielFields::Some);
    assert(page("profile").umbrielFields() == UmbrielFields::None);
    const std::vector<Binding> entries{{.trigger = "Mod+Q", .action = "spawn private-app"}};
    assert(!search("private-app", entries).empty());
    assert(search("private-app", entries, store.writable()).empty());
    assert(!search("shortcuts", model.bindings.items(), store.writable()).empty());
    assert(model.set(setting("layout.gap"), 12) && !store.save(model));
    peer.layers["overrides_path"] = "";
    assert(!peer.load(store, model) && !store.writable());
    peer.layers.erase("overrides_path");
    assert(!peer.load(store, model) && !store.writable());
    assert(model.get("layout.gap") == Value{12});
    peer.layers["overrides_path"] = "/session/overrides.toml";
    peer.layers["base"]["keybinds"]["Mod+Q"]["repeat"] = 42;
    assert(!peer.load(store, model) && !store.writable());
    peer.layers["base"].clear();
    peer.layers["effective"].clear();
  }

  void ruleTargets(Peer& peer) {
    Model model;
    umbriel::Store store;
    assert(peer.load(store, model) && store.writable());
    std::jthread server([&] {
      const auto windows = Json::parse(R"([{"app_id":"z.app"},{"app_id":"a"},{"app_id":"a"},{"app_id":""},{}])");
      assert(peer.request({{"ok", windows}}).at("cmd") == "windows");
      const auto layers = Json::parse(R"([{"namespace":"bar"},{"namespace":"bar"},{"namespace":42},null])");
      assert(peer.request({{"ok", layers}}).at("cmd") == "layers");
      assert(peer.request({{"ok", Json::object()}}).at("cmd") == "layers");
    });
    assert(store.ruleTargets("rules") == (StringList{"a", "z.app"}));
    assert(store.ruleTargets("layers") == StringList{"bar"});
    assert(store.ruleTargets("layers").empty() && store.writable());
  }

  void roundTrip(Peer& peer) {
    Model model;
    umbriel::Store store;
    peer.layers["base"]["layout"]["gap"] = 7;
    peer.layers["base"]["input"]["keyboard"]["layout"] = "us,de";
    peer.layers["base"]["appearance"]["title_bar"]["button_size"] = -1;
    peer.layers["overrides"]["layout"]["gap"] = 10;
    peer.layers["runtime_overrides"]["layout"]["gap"] = 20;
    peer.layers["effective"]["layout"]["gap"] = 20;
    assert(peer.load(store, model) && store.writable() && store.hasRuntimeOverrides());
    assert(model.get("layout.gap") == Value{10});
    assert(model.get("input.keyboard.layout") == Value{"us,de"});
    assert(store.save(model));
    assert(model.set(setting("layout.gap"), 14));
    assert(model.set(setting("input.mouse.sensitivity"), -30));
    peer.layers["overrides"]["layout"]["mode"] = "dwindle";
    const auto rejected = peer.save(store, model, true);
    assert(model.registry.find("layout.gap")->pending());
    const auto edit = peer.save(store, model);
    assert(edit == rejected && edit.at("unset").empty());
    assert((edit.at("set") == Json{{"layout.gap", 14}, {"input.mouse.sensitivity", -0.3}}));
    assert(!model.registry.find("layout.gap")->pending());
    peer.layers["overrides"]["layout"]["gap"] = 14;
    assert(model.registry.reset("layout.gap") && model.get("layout.gap") == Value{7});
    const auto reset = peer.save(store, model);
    assert(reset.at("unset") == Json::array({"layout.gap"}) && reset.at("set").empty());
    assert(model.set(setting("layout.gap"), 11));
    peer.layers["overrides"]["layout"]["gap"] = 9;
    std::jthread server([&] { peer.dump(); });
    assert(!store.save(model) && model.registry.find("layout.gap")->pending());
    server.join();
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
          assert(peer.request({{"ok", peer.outputs}}).at("cmd") == "outputs");
        }
      });
      auto snapshot = umbriel::Store::read();
      assert(snapshot);
      auto result = store.refresh(model, std::move(*snapshot));
      assert(result);
      return *result;
    };
    peer.outputs = Json::parse(R"([{"name":"DP-1"},{"name":"DP-2"}])");
    peer.layers["base"]["appearance"]["corner_shape"] = "smooth";
    assert(peer.load(store, model) && !refresh());
    assert(model.get("appearance.corner_shape") == Value{"Smooth"});
    model.selectDisplay(1);
    model.selectWorkspaceOutput(1);
    peer.outputs[0]["focused"] = true;
    assert(!refresh());
    peer.layers["overrides"]["appearance"]["corner_shape"] = "circular";
    model.editRule("rules", {});
    assert(!refresh() && model.ruleDraft);
    model.ruleDraft.reset();
    assert(refresh() && model.get("appearance.corner_shape") == Value{"Circular"});
    assert(model.selectedDisplay() == 1 && model.workspaceOutput() == 1);
    peer.outputs.erase(0);
    assert(refresh() && model.selectedDisplay() == 0 && model.outputNames() == StringList{"DP-2"});
    peer.outputs.push_back({{"name", "DP-3"}});
    assert(model.set(setting("output.scale"), std::string("125%")));
    assert(!refresh() && model.displayDirty());
    model.discardDisplayDraft();
    assert(refresh() && model.monitors().size() == 2);
    peer.outputs.clear();
    assert(refresh() && model.monitors().empty());
    peer.layers["overrides_path"] = nullptr;
    assert(refresh() && !store.writable());
    peer.layers["overrides_path"] = "/session/overrides.toml";
    peer.layers["base"].clear();
    peer.layers["overrides"].clear();
    assert(refresh() && store.writable());
  }

  void scrollFactors(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& base = peer.layers["base"];
    auto& saved = peer.layers["overrides"];
    base["input"]["mouse"]["scroll_factor"] = 1.5;
    saved["input"]["touchpad"]["scroll_factor"] = 0.755;
    assert(peer.load(store, model));
    assert(model.get("input.mouse.scroll_factor.vertical") == Value{150});
    assert(model.get("input.touchpad.scroll_factor.horizontal") == Value{76});
    assert(store.save(model));
    assert(model.set(setting("input.mouse.scroll_factor.vertical"), 130));
    assert(model.set(setting("input.touchpad.scroll_factor.horizontal"), 110));
    const auto edit = peer.save(store, model);
    assert(edit.at("set").at("input.mouse.scroll_factor.horizontal") == 1.5);
    assert(edit.at("set").at("input.mouse.scroll_factor.vertical") == 1.3);
    const auto& pad = edit.at("set").at("input.touchpad.scroll_factor");
    assert(pad.at("vertical") == 0.755 && pad.at("horizontal") == 1.1);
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
        "curve": "CustomFlow",
        "windows_in": {"curve": "easeoutcubic"},
        "overview": {"workspace_curve": "easeinoutcubic"}
      },
      "keybinds": {"Mod+Q": "window-close"}
    })");
    saved["animation"]["springs"]["SoftSpring"] = {{"damping", 0.8}, {"stiffness", 125}};
    saved["animation"]["overview"]["workspace_curve"] = "SoftSpring";
    assert(peer.load(store, model) && store.writable());
    assert(model.animationCurves == StringList({"CustomFlow", "SoftSpring"}));
    assert(model.get("animation.curve") == Value{"CustomFlow"});
    assert(model.get("animation.windows_in.curve") == Value{"easeoutcubic"});
    assert(model.get("animation.overview.workspace_curve") == Value{"SoftSpring"});
    assert(model.bindings.items().size() == 1 && store.save(model));
    assert(model.bindings.save({.trigger = "Mod+Q", .action = "spawn kitty"}, 0));
    const auto edit = peer.save(store, model);
    assert((edit.at("set") == Json{{"keybinds.\"Mod+Q\"", "spawn kitty"}}));
    assert(edit.at("unset").empty());
    assert(model.set(setting("animation.curve"), std::string("SoftSpring")));
    assert(model.registry.reset("animation.overview.workspace_curve"));
    assert(model.get("animation.overview.workspace_curve") == Value{"easeinoutcubic"});
    const auto change = peer.save(store, model);
    assert((change.at("set") == Json{{"animation.curve", "SoftSpring"}}));
    assert(change.at("unset") == Json::array({"animation.overview.workspace_curve"}));
    base.clear();
    saved.clear();
  }

  void unsupportedField(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& saved = peer.layers["overrides"];
    saved["layout"]["mode"] = "future-layout";
    assert(peer.load(store, model) && store.writable());
    assert(!model.registry.find("layout.mode")->supported);
    assert(!model.set(setting("layout.mode"), std::string("Dwindle")));
    assert(model.resetPage("layout"));
    assert(model.set(setting("layout.gap"), 12));
    const auto edit = peer.save(store, model);
    assert((edit.at("set") == Json{{"layout.gap", 12}}));
    assert(edit.at("unset").empty());
    saved.clear();
    assert(peer.load(store, model) && model.registry.find("layout.mode")->supported);
  }

  void shortcutOptions(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& saved = peer.layers["overrides"];
    assert(peer.load(store, model));
    const auto spread = findAction("overview-toggle")->toggle().value();
    const auto open = findAction("overview-open")->toggle().value();
    const auto confirm = findAction("session-quit")->toggle().value();
    assert(model.bindings.save({.trigger = "Mod+O", .action = spread.command(true)}));
    assert(model.bindings.save({.trigger = "Mod+Shift+O", .action = "window-close", .release = open.command(true)}));
    assert(model.bindings.save({.trigger = "Mod+Q", .action = confirm.command(false)}));
    const auto edit = peer.save(store, model);
    const auto& changes = edit.at("set");
    assert(changes.at(R"(keybinds."Mod+O")") == "overview-toggle spread");
    assert(changes.at(R"(keybinds."Mod+Shift+O")").at("release") == "overview-open spread");
    assert(changes.at(R"(keybinds."Mod+Q")") == "session-quit skip-confirmation");
    saved["keybinds"]["Mod+O"] = changes.at(R"(keybinds."Mod+O")");
    saved["keybinds"]["Mod+Shift+O"] = changes.at(R"(keybinds."Mod+Shift+O")");
    saved["keybinds"]["Mod+Q"] = changes.at(R"(keybinds."Mod+Q")");
    assert(peer.load(store, model));
    const auto& items = model.bindings.items();
    const auto index = [&](std::string_view key) {
      const auto it = std::ranges::find(items, key, &Binding::trigger);
      assert(it != items.end());
      return static_cast<std::size_t>(it - items.begin());
    };
    const auto& binding = items.at(index("Mod+O"));
    assert(bindingLabel(binding) == "Toggle spread overview" && bindingMatches(binding, "spread"));
    assert(spread.checked(binding.action) == true);
    assert(confirm.checked(items.at(index("Mod+Q")).action) == false);
    assert(open.checked(items.at(index("Mod+Shift+O")).release) == true);
    assert(model.bindings.save({.trigger = "Mod+O", .action = spread.command(false)}, index("Mod+O")));
    assert(model.bindings.save({.trigger = "Mod+Q", .action = confirm.command(true)}, index("Mod+Q")));
    const auto reset = peer.save(store, model);
    assert(reset.at("set").size() == 2);
    assert(reset.at("set").at(R"(keybinds."Mod+O")") == "overview-toggle");
    assert(reset.at("set").at(R"(keybinds."Mod+Q")") == "session-quit");
    saved.clear();
  }

  void shortcutsAndRules(Peer& peer) {
    Model model;
    umbriel::Store store;
    auto& base = peer.layers["base"];
    auto& saved = peer.layers["overrides"];
    base["keybinds"]["Mod+Space"] = "spawn launcher";
    base["keybinds"]["submap[nav],Mod+Space"] = "window-close";
    base["window_rule"] = Json::array({{{"blur", true}, {"extra", "one"}}, {{"opacity", 0.75}, {"extra", "two"}}});
    assert(peer.load(store, model));
    assert(model.bindings.items().size() == 2);
    assert(model.bindings.save({.trigger = "Mod+Space", .action = "spawn kitty"}, 0));
    const auto edit = peer.save(store, model);
    assert((edit.at("set") == Json{{"keybinds.\"Mod+Space\"", "spawn kitty"}}));
    saved["keybinds"]["Mod+Space"] = "spawn kitty";
    assert(peer.load(store, model) && model.bindings.items().size() == 2);
    assert(model.bindings.save({.trigger = "Mod+Return", .action = "spawn kitty"}, 0));
    const auto move = peer.save(store, model);
    assert((move.at("set") == Json{{"keybinds.\"Mod+Space\"", "unbind"}, {"keybinds.\"Mod+Return\"", "spawn kitty"}}));
    saved["keybinds"] = {{"Mod+Return", "spawn kitty"}, {"Mod+Space", "unbind"}};
    assert(peer.load(store, model) && model.bindings.items().size() == 2);
    assert(model.bindings.items()[1].context == "nav");
    assert(model.restoreShortcut(1));
    auto& rules = model.collections.at("rules");
    model.editRule("rules", 0);
    assert(model.set(setting("window_rule[].match.app_id"), std::string("^firefox$")));
    assert(model.applyRule() && rules.move(1));
    auto batch = peer.save(store, model);
    assert(batch.at("set").at("keybinds.\"submap[nav],Mod+Space\"") == "unbind");
    const auto& rows = batch.at("set").at("window_rule");
    assert(rows.size() == 2 && rows[0]["extra"] == "two" && rows[1]["match"]["app_id"] == "^firefox$");
    saved["keybinds"]["submap[nav],Mod+Space"] = "unbind";
    saved["window_rule"] = rows;
    assert(rules.remove() && rules.remove());
    auto empty = peer.save(store, model);
    assert(empty.at("set").at("window_rule") == Json::array());
    saved["window_rule"] = Json::array();
    assert(peer.load(store, model) && model.collections.at("rules").entries.empty());
    assert(model.resetPage("rules") && model.resetPage("shortcuts"));
    const auto reset = peer.save(store, model);
    assert(reset.at("set").empty() && reset.at("unset").size() == 4);
    assert(model.collections.at("rules").entries.size() == 2);
    assert(model.bindings.items().size() == 2 && !model.bindings.changed());
    base.clear();
    saved.clear();
  }

  void editCatalog(Model& model) {
    for (const auto& field : settings()) {
      if (!field.globalOverride()) {
        continue;
      }
      auto value = field.initial;
      if (field.control == Control::Choice) {
        value = field.id == "animation.workspaces.style" ? field.choices.front() : field.choices.back();
      }
      if (field.control == Control::OptionalStepper) {
        value = std::optional(field.id == "appearance.title_bar.button_size" ? 22 : field.maximum);
      }
      if (field.control == Control::Toggle) {
        value = !std::get<bool>(value);
      }
      if (field.id == "input.tablet.calibration_matrix") {
        value = "1 0 0 0 1 0";
      }
      if (field.id == "general.autostart") {
        value = StringList{"example"};
      }
      if (field.id == "layout.new_exits_fullscreen") {
        value = StringList{"Tiled", "Pinned"};
      }
      if (field.outputSelector()) {
        value = "HDMI-A-1";
      }
      assert(model.set(field, value));
    }
  }

  void catalogRoundTrip(Peer& peer) {
    Model model;
    umbriel::Store store;
    assert(peer.load(store, model));
    editCatalog(model);
    const auto edit = peer.save(store, model);
    auto& doc = peer.layers["overrides"];
    for (const auto& [id, value] : edit.at("set").items()) {
      umbriel::patch(doc, id, value);
    }
    Model reopened;
    assert(peer.load(store, reopened));
    for (const auto& field : settings()) {
      if (!field.globalOverride()) {
        continue;
      }
      assert(model.get(field) == reopened.get(field));
      assert(reopened.registry.find(field.id)->savedOverride == model.registry.find(field.id)->overrideValue);
    }
    assert(doc["animation"]["windows_drag"]["settle_after_pause_s"] == 0.25);
    assert(doc["input"]["keyboard"]["layout"] == "gb");
    assert(doc["input"]["tablet"]["calibration_matrix"].size() == 6);
    assert(doc["layout"]["new_exits_fullscreen"][0] == "tiled");
    assert(doc["appearance"]["title_bar"]["buttons"][0] == "minimize");
    for (const auto& field : settings()) {
      if (field.globalOverride()) {
        assert(reopened.registry.reset(field.id));
      }
    }
    const auto reset = peer.save(store, reopened);
    assert(reset.at("unset").size() == edit.at("set").size());
    doc.clear();
  }

  void outputs(Peer& peer) {
    Model model;
    model.setMonitors(
        {{.name = "DP-4", .width = 1920, .height = 1080, .modes = {{"1920 × 1080", "60 Hz"}}},
         {.name = "HDMI.1", .width = 1200, .height = 900}}
    );
    umbriel::Store store;
    assert(peer.load(store, model));
    assert(model.set(setting("output.scale"), std::string("150%")));
    assert(model.set(setting("output.mode"), std::string("1920 × 1080")));
    assert(model.set(setting("output.refresh"), std::string("60 Hz")));
    assert(model.moveDisplay(0, {32, -720}) && model.beginDisplayPreview());
    model.selectWorkspaceOutput(1);
    assert(model.set(setting("output.min_workspaces"), 3));
    const auto preview = peer.save(store, model);
    assert((preview.at("set") == Json{{R"(output."HDMI.1".min_workspaces)", 3}}));
    peer.layers["overrides"]["output"]["HDMI.1"]["min_workspaces"] = 3;
    assert(model.set(setting("output.workspaces"), std::string("Named")));
    assert(!model.set(setting("output.workspaces.names"), StringList{"Files", "Files"}));
    assert(model.set(setting("output.workspaces.names"), StringList{"Files", "Code"}));
    model.keepDisplays();
    const auto commit = peer.save(store, model);
    assert(commit.at("unset") == Json::array({R"(output."HDMI.1".min_workspaces)"}));
    const auto& edits = commit.at("set");
    assert(edits.at(R"(output."HDMI.1".workspaces)")[0] == "Files");
    assert(edits.at("output.DP-4.position") == Json::array({32, -720}));
    assert(edits.at(R"(output."HDMI.1".position)") == Json::array({1280, 0}));
    assert(edits.at("output.DP-4.mode") == "1920x1080@60");
    assert(edits.at("output.DP-4.scale") == 1.5);

    // Neither a missing position on a sibling nor a disconnected output should flatten the two layers.
    peer.layers["base"]["output"]["DP-4"] = {{"position", {-1920, 80}}, {"mode", "1920x1080"}};
    peer.layers["overrides"]["output"] = {
        {"HDMI.1", {{"position", {0, 110}}}}, {"unplugged", {{"position", {1200, 0}}}}
    };
    assert(peer.load(store, model));
    auto layout = model.displayLayout();
    assert((layout[0].position == DisplayPosition{-1920, 80}));
    assert((layout[1].position == DisplayPosition{0, 110}));
    assert(model.moveDisplay(1, {-1920, -820}) && model.beginDisplayPreview());
    model.keepDisplays();
    const auto moved = peer.save(store, model);
    assert((moved.at("set") == Json{{R"(output."HDMI.1".position)", {-1920, -820}}}));
    assert(moved.at("unset").empty());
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
    assert(peer.load(store, model));
    assert(model.monitors().size() == 3 && model.displayLayout().size() == 2);
    assert(model.get("output.mode") == Value{"2560 × 1440"});
    assert(model.get("output.refresh") == Value{"359.979 Hz"});
    assert(model.get("output.scale") == Value{"125%"} && model.displayLayout()[0].width == 2048);
    assert(model.get("output.workspaces.count") == Value{9});
    assert((model.displayChoices(setting("output.refresh")) == StringList{"359.979 Hz", "119.88 Hz"}));
    assert(!model.set(setting("output.refresh"), std::string("144 Hz")));
    assert(model.set(setting("output.refresh"), std::string("119.88 Hz")));
    model.selectDisplay(1);
    assert(model.get("output.refresh") == Value{"164.917 Hz"});
    assert(model.displayLayout()[1].position.x == 2560);
    assert(model.moveDisplay(1, {2048, 0}));
    assert(model.beginDisplayPreview());
    model.keepDisplays();
    const auto commit = peer.save(store, model);
    assert(
        (commit.at("set")
         == Json{{R"(output."Panel abc 123".mode)", "2560x1440@119.88"}, {"output.dp-2.position", {2048, 0}}})
    );
    assert(commit.at("unset").empty());
    peer.layers["overrides"]["output"]["Panel abc 123"]["mode"] = "2560x1440@119.88";
    peer.layers["overrides"]["output"]["dp-2"]["position"] = {2048, 0};
    assert(peer.load(store, model));
    assert(model.get("output.refresh") == Value{"119.88 Hz"});
    assert(model.resetPage("displays") && model.displayDirty());
    assert(model.get("output.refresh") == Value{"359.979 Hz"});
    assert(model.displayLayout()[1].position.x == 2560);
    assert(model.beginDisplayPreview());
    model.keepDisplays();
    const auto reset = peer.save(store, model);
    assert(reset.at("set").empty());
    assert(
        reset.at("unset")
        == Json::array({R"(output."Panel abc 123".mode)", R"(output."Panel abc 123".scale)", "output.dp-2.position"})
    );
  }

  void displayPreview(Peer& peer) {
    using Error = umbriel::Store::PreviewError;
    Model model;
    umbriel::Store store;
    peer.outputs = Json::parse(R"([
      {"name":"DP-1","enabled":true,"scale":1.0,"position":{"x":0,"y":0},"logical_size":{"width":3072,"height":1728}},
      {"name":"HDMI-A-1","enabled":true,"position":{"x":3072,"y":0},"logical_size":{"width":1920,"height":1080}}
    ])");
    auto& runtime = peer.layers["runtime_overrides"];
    auto& saved = peer.layers["overrides"];
    runtime["layout"]["gap"] = 9;
    peer.layers["base"] = Json::object();
    saved = Json::object();
    assert(peer.load(store, model));

    const auto inventory = [&] {
      peer.dump();
      assert(peer.request({{"ok", peer.outputs}}).at("cmd") == "outputs");
    };
    const auto reject = [&](Error error, Json reply = nullptr) {
      std::jthread server([&] {
        inventory();
        if (!reply.is_null()) {
          assert(peer.request(reply).at("cmd") == "output-preview");
        }
      });
      assert(store.previewDisplays(model) == std::unexpected(error));
      assert(!model.displayPreviewing() && model.displayDirty());
      assert(store.endDisplayPreview());
    };
    const auto preview = [&](int id, const Json& set, const Json& unset = Json::array()) {
      std::jthread server([&] {
        inventory();
        auto request = peer.request({{"ok", {{"id", id}, {"timeout_ms", 12500}}}});
        assert((request == Json{{"cmd", "output-preview"}, {"set", set}, {"unset", unset}}));
      });
      assert(store.previewDisplays(model) == std::chrono::milliseconds(12500));
      assert(model.displayPreviewing() && !store.save(model));
    };
    const auto confirm = [&](int id) {
      std::jthread server([&] {
        assert((peer.request({{"ok", nullptr}}) == Json{{"cmd", "output-confirm"}, {"id", id}}));
        inventory();
      });
      assert(store.keepDisplays(model) && !model.displayDirty() && !model.displayPreviewing());
      assert(store.endDisplayPreview());
    };

    assert(model.set(setting("output.scale"), std::string("125%")));
    runtime["output"]["DP-1"]["scale"] = 1.2;
    reject(Error::RuntimeConflict);
    runtime.erase("output");
    peer.outputs[0]["scale"] = 1.5;
    reject(Error::Outdated);
    peer.outputs[0]["scale"] = 1.0;
    reject(Error::Unsupported, {{"err", "unknown command: output-preview"}});
    reject(Error::Busy, {{"err", "an output preview is already active"}});
    reject(Error::Failed, {{"err", "bad mode"}});
    reject(Error::Failed, {{"ok", {{"id", 1}, {"timeout_ms", -1}}}});
    preview(41, {{"output.DP-1.scale", 1.25}});
    {
      std::jthread server([&] {
        assert((peer.request({{"ok", nullptr}}) == Json{{"cmd", "output-revert"}, {"id", 41}}));
      });
      model.revertDisplays();
      assert(store.endDisplayPreview());
    }
    assert(saved.empty() && runtime.at("layout").at("gap") == 9);
    assert(model.get("output.scale") == Value{"100%"});

    // Drag the second screen left, keep it, then immediately put it back on the right.
    model.selectDisplay(1);
    assert(model.moveDisplay(1, {-1920, 0}));
    preview(42, {{"output.DP-1.position", {0, 0}}, {"output.HDMI-A-1.position", {-1920, 0}}});
    saved["output"]["DP-1"]["position"] = {0, 0};
    saved["output"]["HDMI-A-1"]["position"] = {-1920, 0};
    peer.outputs[1]["position"]["x"] = -1920;
    confirm(42);
    assert(model.selectedDisplay() == 1 && model.monitors()[1].position->x == -1920);
    assert(model.moveDisplay(1, {3072, 1}));
    preview(43, {{"output.HDMI-A-1.position", {3072, 1}}});
    saved["output"]["HDMI-A-1"]["position"] = {3072, 1};
    peer.outputs[1]["position"] = {{"x", 3072}, {"y", 1}};
    confirm(43);

    assert(model.resetPage("displays"));
    preview(44, Json::object(), {"output.DP-1.position", "output.HDMI-A-1.position"});
    // An expired or hotplug-cancelled preview must never save or remove a newer one.
    {
      std::jthread server([&] {
        const Json expired{{"err", "unknown output preview"}};
        assert((peer.request(expired) == Json{{"cmd", "output-confirm"}, {"id", 44}}));
        assert((peer.request(expired) == Json{{"cmd", "output-revert"}, {"id", 44}}));
      });
      assert(!store.keepDisplays(model));
      model.revertDisplays();
      assert(store.endDisplayPreview());
    }
    assert(model.displayLayout()[1].position.y == 1);
  }
} // namespace

int main(int argc, char** argv) {
  g_autofree char* home = g_dir_make_tmp("pollen-settings-XXXXXX", nullptr);
  assert(home);
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  Peer peer(home);
  if (argc == 2) {
    Model model;
    umbriel::Store store;
    peer.layers = Json::parse(std::ifstream(argv[1]));
    std::vector<Monitor> monitors;
    for (const auto& [name, output] : umbriel::atPath(peer.layers, "base.output").items()) {
      monitors.push_back({.name = name});
    }
    model.setMonitors(std::move(monitors));
    if (auto result = peer.load(store, model); !result) {
      g_printerr("%s\n", result.error().c_str());
      return 1;
    }
    g_print(
        "Loaded %zu shortcuts, %zu window rules and %zu displays.\n", model.bindings.items().size(),
        model.collections.at("rules").entries.size(), model.monitors().size()
    );
    assert(!store.writable() || store.save(model));
  } else {
    disabled(peer);
    ruleTargets(peer);
    roundTrip(peer);
    refresh(peer);
    scrollFactors(peer);
    animationCurves(peer);
    unsupportedField(peer);
    shortcutOptions(peer);
    shortcutsAndRules(peer);
    catalogRoundTrip(peer);
    outputs(peer);
    liveDisplays(peer);
    displayPreview(peer);
  }
  fs::remove_all(home);
}
