#include "backends/desktop/store.h"
#include "catalog/catalog.h"
#include "catalog/value_codec.h"
#include "desktop_schema.h"
#include "features/notifications/rules.h"
#include "mock_desktop_server.h"
#include "model/model.h"
#include "pollen-desktop-ipc/client.h"
#include "test_check.h"

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_set>

using nlohmann::json;
using pollen::MockDesktopServer;
using pollen::Model;
using pollen::setting;
using pollen::TemplateReply;
using pollen::desktop::Store;

namespace {
  namespace ipc = pollen::desktop::ipc;
  namespace community = ipc::community;

  void notificationPatterns() {
    pollen::notifications::Draft draft({});
    TEST_CHECK(draft.error());
    draft.message = R"(C++ [build] (2.0)? $5 \\)";
    TEST_CHECK(!draft.error());
    const auto saved = draft.result({});
    TEST_CHECK(saved.matchContent == R"(C\+\+ \[build\] \(2\.0\)\? \$5 \\\\)");
    pollen::notifications::Draft reopened(saved);
    TEST_CHECK(!reopened.regex && reopened.message == draft.message);
    TEST_CHECK(reopened.result({saved}) == saved);
    draft.message = "[";
    TEST_CHECK(!draft.error());
    draft.regex = true;
    TEST_CHECK(draft.error());
    draft.message = R"(meeting|call\s+started)";
    TEST_CHECK(!draft.error());
    const auto pattern = draft.result({saved});
    TEST_CHECK(pattern.name != saved.name);
    pollen::notifications::Draft advanced(pattern);
    TEST_CHECK(advanced.regex && !advanced.expanded && advanced.message == draft.message);
    TEST_CHECK(advanced.result({}) == pattern);
    for (const int ms : {0, 2500, 5000}) {
      auto timed = saved;
      timed.overrideDuration = ms;
      pollen::notifications::Draft edit(timed);
      TEST_CHECK(!edit.expanded && edit.result({}) == timed);
      if (ms > 0) {
        TEST_CHECK(edit.timedDuration == ms);
      }
    }
  }

  void notificationOverrides() {
    MockDesktopServer server;
    const auto& field = setting(pollen::kNotificationFilters);
    auto& notification = server.base["notification"];
    notification["filter"] =
        json::parse(R"({"chat":{"match":"Chat","override_duration":5000,"allowed_urgencies":["critical"]}})");
    const auto original = notification;
    Store store(server.socketPath);
    Model model;
    TEST_CHECK(store.load(model));
    auto rules = std::get<pollen::NotificationFilters>(model.get(field));
    TEST_CHECK(rules.size() == 1 && rules.front().overrideDuration == 5000);
    rules.front().enabled = false;
    rules.insert(rules.begin(), {.name = "quiet", .matchContent = "Music", .playSound = false, .overrideDuration = 0});
    TEST_CHECK(model.set(field, rules) && store.save(model));
    TEST_CHECK(server.overrides["notification"]["filter"]["chat"] == json({{"enabled", false}}));
    TEST_CHECK(store.load(model) && model.get(field) == pollen::Value{rules});
    rules.front().overrideDuration.reset();
    std::ranges::reverse(rules);
    TEST_CHECK(model.set(field, rules) && store.save(model));
    TEST_CHECK(store.load(model) && model.get(field) == pollen::Value{rules});
    rules.pop_back();
    TEST_CHECK(model.set(field, rules) && store.save(model));
    TEST_CHECK(!server.overrides["notification"]["filter"].contains("quiet"));
    TEST_CHECK(!server.overrides["notification"].contains("filter_order"));
    model.resetField(field);
    TEST_CHECK(store.save(model));
    TEST_CHECK(server.effective()["notification"] == original);
    TEST_CHECK(server.base["notification"] == original);
  }
} // namespace

int main() {
  pollen::loadDesktopSchema();
  notificationPatterns();
  notificationOverrides();
  MockDesktopServer server;
  Store store(server.socketPath);
  Model model;

  {
    using community::State;
    const auto deadline = [] { return std::chrono::steady_clock::now() + std::chrono::seconds(2); };
    const auto catalog = [&] { return ipc::communityTemplates(server.socketPath, deadline()); };
    const auto review = [&] { return ipc::communityTemplate(server.socketPath, "test-app", deadline()); };
    TEST_CHECK(catalog() == community::TemplateCatalog{State::Ready, {{"test-app", "Terminal"}}});
    const auto details = review();
    TEST_CHECK(details && details->state == State::Ready && details->name == "Test App");
    TEST_CHECK(details->files == pollen::StringList{"README.md", "template.toml"});
    TEST_CHECK(details->entries.size() == 1);
    const auto& entry = details->entries.front();
    TEST_CHECK(entry.outputs == pollen::StringList{"dark.css", "light.css"});
    TEST_CHECK(entry.reload == R"({"process":"test-app","signal":"SIGUSR1"})");
    TEST_CHECK(details->reloadApproval == R"(test-app:{"colors":{"process":"test-app","signal":"SIGUSR1"}})");
    const auto unknown = ipc::communityTemplate(server.socketPath, "missing", deadline());
    TEST_CHECK(!unknown && unknown.error() == "unknown template");
    server.templateReply = TemplateReply::Offline;
    TEST_CHECK(catalog() == community::TemplateCatalog{.state = State::Offline});
    TEST_CHECK(review() == community::TemplateReview{.state = State::Offline});
    server.templateReply = TemplateReply::Malformed;
    TEST_CHECK(!catalog() && !review());
  }

  TEST_CHECK(std::get<std::string>(model.get("shell.panel.control_center_placement")) == "Attached");

  // 1. Load hydrates inherited base values that differ from catalog defaults.
  TEST_CHECK(store.load(model).has_value());
  TEST_CHECK(std::get<std::string>(model.get("theme.mode")) == "Automatic");
  TEST_CHECK(std::get<std::string>(model.get("theme.source")) == "From wallpaper");
  TEST_CHECK(std::get<std::string>(model.get("theme.shell_mode")) == "Follow apps");
  TEST_CHECK(std::get<bool>(model.get("theme.pure_black_dark")) == true);
  TEST_CHECK(std::get<bool>(model.get("theme.templates.enable_builtin_templates")) == false);
  TEST_CHECK(!model.isVisible(setting("theme.templates.builtin_ids")));
  TEST_CHECK(model.builtinTemplates.size() == 2);
  TEST_CHECK(model.builtinTemplates[0].name == "GTK 3");
  TEST_CHECK(
      model.builtinTemplates[1].name == "gtk4" && model.builtinTemplates[1].outputs == pollen::StringList{"gtk.css"}
  );
  TEST_CHECK(std::get<int>(model.get("shell.corner_radius_scale")) == 125);
  TEST_CHECK(std::get<int>(model.get("shell.font.size")) == 160);
  TEST_CHECK(store.palette().at("colors").at("primary") == "#112233ff");
  TEST_CHECK(std::get<std::string>(model.get("wallpaper.fill_mode")) == "Fit");
  TEST_CHECK(std::get<std::string>(model.get("wallpaper.automation.order")) == "Alphabetical");
  TEST_CHECK(std::get<int>(model.get("wallpaper.transition_duration")) == 1500);
  TEST_CHECK(std::get<std::string>(model.get("shell.panel.control_center_placement")) == "Floating");
  TEST_CHECK(std::get<int>(model.get("notification.scale")) == 150);
  TEST_CHECK(std::get<int>(model.get("notification.max_visible")) == 10);
  TEST_CHECK(std::get<int>(model.get("notification.history_retention_hours")) == 8760);
  TEST_CHECK(std::get<std::string>(model.get("theme.wallpaper_scheme")) == "m3-rainbow");
  TEST_CHECK(std::get<std::string>(model.get("audio.sound_theme")) == "freedesktop");
  TEST_CHECK(std::get<std::string>(model.get("shell.screenshot.format")) == "WebP");
  TEST_CHECK(std::get<bool>(model.get("shell.screenshot.confirm_region")));
  TEST_CHECK(std::get<std::string>(model.get("shell.screenshot.region_modifier")) == "space");
  TEST_CHECK(std::get<std::string>(model.get("shell.launcher.search_position")) == "Top");
  TEST_CHECK(std::get<std::string>(model.get("shell.launcher.auto_paste")) == "Ctrl+V");
  TEST_CHECK(!std::get<bool>(model.get("desktop_widgets.enabled")));
  TEST_CHECK(std::get<int>(model.get("calendar.reminders.default_lead_minutes")) == 95);

  TEST_CHECK(model.set(setting("shell.panel.control_center_placement"), std::string("Attached")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["shell"]["panel"]["control_center_placement"] == "attached");

  // 2. Setting pure_black_dark to false (the catalog default, NOT base!) must send `set`, not `unset`.
  TEST_CHECK(model.set(setting("theme.pure_black_dark"), false));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(model.changed(setting("theme.pure_black_dark")));
  TEST_CHECK(server.overrides["theme"]["pure_black_dark"] == false);

  TEST_CHECK(model.set(setting("shell.screenshot.region_modifier"), std::string("ctrl")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["shell"]["screenshot"]["region_modifier"] == "ctrl");

  // Enum keys translate UI labels <-> wire values bidirectionally.
  TEST_CHECK(model.set(setting("theme.mode"), std::string("Light")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["theme"]["mode"] == "light");
  TEST_CHECK(model.set(setting("theme.source"), std::string("Built-in")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["theme"]["source"] == "builtin");

  // Percent key scales 150 -> 1.5 over IPC.
  TEST_CHECK(model.set(setting("shell.corner_radius_scale"), 150));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["shell"]["corner_radius_scale"] == 1.5);

  // 3. Reopen into a fresh model/store sees the persisted overrides.
  Store reopenedStore(server.socketPath);
  Model reopened;
  TEST_CHECK(reopenedStore.load(reopened).has_value());
  TEST_CHECK(std::get<std::string>(reopened.get("theme.mode")) == "Light");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.source")) == "Built-in");
  TEST_CHECK(std::get<bool>(reopened.get("theme.pure_black_dark")) == false);
  TEST_CHECK(std::get<int>(reopened.get("shell.corner_radius_scale")) == 150);

  TEST_CHECK(std::get<std::string>(reopened.get("shell.screenshot.region_modifier")) == "ctrl");
  TEST_CHECK(reopened.resetPage("screenshots") && reopenedStore.save(reopened));

  TEST_CHECK(std::get<std::string>(reopened.get("shell.panel.control_center_placement")) == "Attached");
  TEST_CHECK(reopened.resetPage("panels") && reopenedStore.save(reopened));
  TEST_CHECK(std::get<std::string>(reopened.get("shell.panel.control_center_placement")) == "Floating");

  // 4. Reset page sends `unset` for appearance keys and hydrates back to inherited base (auto/wallpaper/true/125%).
  TEST_CHECK(reopened.resetPage("appearance") && reopenedStore.save(reopened));
  TEST_CHECK(server.overrides.empty());
  TEST_CHECK(std::get<std::string>(reopened.get("theme.mode")) == "Automatic");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.source")) == "From wallpaper");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.shell_mode")) == "Follow apps");
  TEST_CHECK(std::get<bool>(reopened.get("theme.pure_black_dark")) == true);
  TEST_CHECK(std::get<bool>(reopened.get("theme.templates.enable_builtin_templates")) == false);
  TEST_CHECK(std::get<int>(reopened.get("shell.corner_radius_scale")) == 125);

  {
    const auto& field = setting("theme.templates.community_ids");
    const pollen::StringList inherited{"tern", "unknown_app"};
    TEST_CHECK(reopened.get(field) == pollen::Value{inherited});
    const pollen::StringList added{"tern", "unknown_app", "test-app"};
    const auto& approvals = setting("theme.templates.reload_approvals");
    const std::string tern = R"(tern:{"colors":{"command":["tern","reload"]}})";
    const std::string current = R"(test-app:{"colors":{"process":"test-app","signal":"SIGUSR1"}})";
    TEST_CHECK(reopened.setCommunityTemplate("test-app", true) && reopenedStore.save(reopened));
    TEST_CHECK(store.load(model) && model.get(field) == pollen::Value{added});
    TEST_CHECK(model.get(approvals) == pollen::Value{pollen::StringList{tern}});
    TEST_CHECK(!model.setCommunityTemplate("test-app", true, tern));
    TEST_CHECK(
        model.setCommunityTemplate("test-app", true, R"(test-app:{"colors":{"command":["test-app","reload"]}})")
    );
    TEST_CHECK(model.setCommunityTemplate("test-app", true, current) && store.save(model));
    TEST_CHECK(
        reopenedStore.load(reopened) && reopened.get(approvals) == pollen::Value{pollen::StringList{tern, current}}
    );
    TEST_CHECK(reopened.setCommunityTemplate("test-app", true) && reopenedStore.save(reopened));
    TEST_CHECK(store.load(model) && model.get(approvals) == pollen::Value{pollen::StringList{tern}});
    const pollen::StringList removed{"unknown_app", "test-app"};
    TEST_CHECK(model.setCommunityTemplate("tern", false) && store.save(model));
    TEST_CHECK(reopenedStore.load(reopened) && reopened.get(field) == pollen::Value{removed});
    TEST_CHECK(std::get<pollen::StringList>(reopened.get(approvals)).empty());
    TEST_CHECK(reopened.resetPage("templates") && reopenedStore.save(reopened));
    TEST_CHECK(reopened.get(field) == pollen::Value{inherited} && server.overrides.empty());
  }

  const auto& black = setting("theme.pure_black_dark");
  TEST_CHECK(!reopened.changed(black));
  TEST_CHECK(reopened.set(black, false) && reopenedStore.save(reopened));
  TEST_CHECK(reopened.set(black, true) && reopenedStore.save(reopened));
  TEST_CHECK(server.overrides.empty() && !reopened.changed(black));

  const auto& lead = setting("calendar.reminders.default_lead_minutes");
  const auto& date = setting("shell.date_format");
  TEST_CHECK(reopened.set(lead, 80) && reopened.set(date, std::string("%d %B")));
  server.rejectWrites = true;
  TEST_CHECK(!reopenedStore.save(reopened));
  TEST_CHECK(reopened.changed(lead) && server.overrides.empty());
  server.rejectWrites = false;
  TEST_CHECK(reopenedStore.save(reopened));
  const auto& reminders = server.overrides.at("calendar").at("reminders");
  TEST_CHECK(reminders.at("default_lead_minutes") == 80);
  TEST_CHECK(!reminders.contains("enabled"));
  TEST_CHECK(server.overrides.at("shell").at("date_format") == "%d %B");
  server.rejectWrites = true;
  TEST_CHECK(reopened.resetPage(pollen::kRegionTimePage) && reopened.get(lead) == pollen::Value{80});
  TEST_CHECK(reopened.resetPage("calendar") && !reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(lead) == pollen::Value{95} && reopened.state.find(lead.id)->pending());
  TEST_CHECK(server.overrides.at("calendar").at("reminders").at("default_lead_minutes") == 80);
  server.rejectWrites = false;
  TEST_CHECK(reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(lead) == pollen::Value{95} && !reopened.changed(lead));
  TEST_CHECK(reopened.get(date) == date.initial);

  // A second client may change a different key, but not overwrite a pending edit.
  TEST_CHECK(store.load(model));
  TEST_CHECK(model.set(lead, 85) && store.save(model));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == true);
  TEST_CHECK(reopened.get(lead) == pollen::Value{85});
  TEST_CHECK(reopened.set(lead, 75));
  TEST_CHECK(model.set(lead, 70) && store.save(model));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == false);
  TEST_CHECK(!reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(lead) == pollen::Value{75});
  TEST_CHECK(reopened.resetPage("calendar") && !reopenedStore.save(reopened));
  TEST_CHECK(reopened.state.find(lead.id)->pending());
  TEST_CHECK(reopenedStore.load(reopened) && reopened.get(lead) == pollen::Value{70});
  TEST_CHECK(model.set(black, false) && store.save(model));
  TEST_CHECK(reopened.set(lead, 65) && reopenedStore.save(reopened));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == true);
  TEST_CHECK(reopened.get(black) == pollen::Value{false});
  TEST_CHECK(store.load(model) && model.get(lead) == pollen::Value{65} && model.get(black) == pollen::Value{false});

  TEST_CHECK(model.set(setting("idle.behavior.lock.timeout"), 12));
  TEST_CHECK(model.get("desktop_icons.output") == pollen::Value{std::string{}});
  TEST_CHECK(model.get("desktop_icons.insert_hint") == pollen::Value{false});
  TEST_CHECK(model.get("desktop_icons.locked") == pollen::Value{false});
  TEST_CHECK(!model.isVisible(setting("desktop_icons.locked")));
  TEST_CHECK(model.set(setting("desktop_icons.enabled"), true));
  TEST_CHECK(model.isVisible(setting("desktop_icons.locked")));
  TEST_CHECK(model.set(setting("desktop_icons.insert_hint"), true));
  TEST_CHECK(model.set(setting("desktop_icons.locked"), true));
  TEST_CHECK(!model.isVisible(setting("desktop_icons.insert_hint")));
  TEST_CHECK(model.set(setting("desktop_icons.size"), std::string("Large")));
  TEST_CHECK(model.set(setting("desktop_icons.output"), std::string("HDMI-A-1")));
  TEST_CHECK(model.set(setting("notification.scale"), 63));
  TEST_CHECK(model.set(setting("notification.show_actions"), false));
  TEST_CHECK(model.set(setting("nightlight.temperature_night"), 6500));
  TEST_CHECK(model.get("nightlight.temperature_day") == pollen::Value{6600});
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides["idle"]["behavior"]["lock"]["timeout"] == 720);
  TEST_CHECK(server.overrides["notification"]["scale"] == 0.63);
  TEST_CHECK(server.overrides["notification"]["show_actions"] == false);
  TEST_CHECK(server.overrides["nightlight"]["temperature_day"] == 6600);
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopened.get("idle.behavior.lock.timeout") == pollen::Value{12});
  TEST_CHECK(reopened.get("notification.scale") == pollen::Value{63});
  TEST_CHECK(server.overrides["desktop_icons"]["size"] == "large");
  TEST_CHECK(reopened.get("desktop_icons.enabled") == pollen::Value{true});
  TEST_CHECK(reopened.get("desktop_icons.insert_hint") == pollen::Value{true});
  TEST_CHECK(reopened.get("desktop_icons.locked") == pollen::Value{true});
  TEST_CHECK(reopened.set(setting("desktop_icons.locked"), false));
  TEST_CHECK(reopened.isVisible(setting("desktop_icons.insert_hint")));
  TEST_CHECK(reopened.set(setting("desktop_icons.insert_hint"), false));
  TEST_CHECK(reopened.get("desktop_icons.output") == pollen::Value{std::string("HDMI-A-1")});
  TEST_CHECK(reopened.set(setting("desktop_icons.output"), std::string{}));
  TEST_CHECK(reopenedStore.save(reopened));
  TEST_CHECK(!server.overrides.at("desktop_icons").contains("output"));
  TEST_CHECK(!server.overrides.at("desktop_icons").contains("insert_hint"));
  TEST_CHECK(!server.overrides.at("desktop_icons").contains("locked"));
  TEST_CHECK(reopened.get("desktop_icons.output") == pollen::Value{std::string{}});
  TEST_CHECK(reopened.set(setting("nightlight.temperature_day"), 4000));
  TEST_CHECK(reopenedStore.save(reopened));
  TEST_CHECK(server.overrides["nightlight"]["temperature_night"] == 3900);

  // Unknown wire values disable only their own control and survive edits elsewhere.
  const auto& mode = setting("theme.mode");
  server.overrides["theme"]["mode"] = "unrecognized";
  TEST_CHECK(store.load(model) && !model.supported(mode));
  TEST_CHECK(!model.set(mode, std::string("Light")));
  TEST_CHECK(model.resetPage("appearance") && store.save(model));
  TEST_CHECK(server.overrides["theme"]["mode"] == "unrecognized");
  TEST_CHECK(model.set(lead, 60) && store.save(model));
  TEST_CHECK(server.overrides["theme"]["mode"] == "unrecognized");
  server.overrides["theme"]["mode"] = "light";
  TEST_CHECK(store.refresh(model, store.read().value()) == true);
  TEST_CHECK(model.supported(mode) && model.get(mode) == pollen::Value{"Light"});

  // A file-defined bar is authoritative, even when its name matches an implicit bar.
  server.base["bar"] = json::parse(R"({"order":["bottom"],"bottom":{"center":["dock"]}})");
  server.base["widget"]["dock"] = {{"appearance", "unknown"}, {"pinned", {"org.example.File"}}};
  TEST_CHECK(store.load(model) && model.bars().size() == 1);
  TEST_CHECK(model.get("bar.position") == pollen::Value{"Top"} && model.get("bar.fit_content") == pollen::Value{false});
  model.selectWidget("dock");
  TEST_CHECK(!model.supported(setting("widget.dock.appearance")));
  TEST_CHECK(model.set(setting("widget.dock.magnification_scale"), 155) && store.save(model));
  TEST_CHECK(server.overrides.at("widget").at("dock") == json::parse(R"({"magnification_scale":1.55})"));
  TEST_CHECK(!server.overrides.contains("bar"));
  TEST_CHECK(model.set(setting("widget.dock.pinned"), pollen::StringList{"org.example.Editor"}));
  server.overrides["widget"]["dock"]["pinned"] = {"org.example.New"};
  TEST_CHECK(!store.save(model));
  TEST_CHECK(
      store.load(model) && model.get("widget.dock.pinned") == pollen::Value{pollen::StringList{"org.example.New"}}
  );
  model.resetWidget();
  TEST_CHECK(
      store.save(model) && model.get("widget.dock.pinned") == pollen::Value{pollen::StringList{"org.example.File"}}
  );

  {
    server.widgetTypes.push_back(json::parse(R"({
      "type":"local.tools/power:status","label":"Power","icon":"bolt","fields":[
        {"key":"mode","control":"select","default":"watts","options":[
          {"value":"watts","label":"Watts"},{"value":"rate","label":"Change"}]},
        {"key":"precision","label":"Decimals","control":"int","min":0,"max":3,"default":1,
         "visible_when":{"any":[{"key":"mode","values":["rate"]}]}},
        {"key":"background","control":"bool","default":false,"inherits_from_bar":true},
        {"key":"aliases","control":"string_map","default":{}},
        {"key":"keys","control":"string_list","secret":true,"default":[]}
      ]})"));
    TEST_CHECK(store.load(model));
    const auto& type = model.widgetTypes.back().type;
    const auto a = model.addWidget(type);
    const auto b = model.addWidget(type);
    TEST_CHECK(model.set(setting("bar.center"), pollen::StringList{a, b}));
    model.selectWidget(a);
    const auto& precision = setting("widget.local.tools/power:status.precision");
    TEST_CHECK(!model.isVisible(precision));
    TEST_CHECK(model.set(setting("widget.local.tools/power:status.mode"), std::string("rate")));
    TEST_CHECK(model.isVisible(precision) && !model.set(precision, 4) && model.set(precision, 3));
    const auto& background = setting("widget.local.tools/power:status.background");
    TEST_CHECK(
        model.set(setting("bar.widget_background.enabled"), true) && model.get(background) == pollen::Value{true}
    );
    const auto& aliases = setting("widget.local.tools/power:status.aliases");
    TEST_CHECK(!model.set(aliases, std::string(R"({"oops":42})")));
    TEST_CHECK(model.set(aliases, std::string(R"({"red":"bad"})")));
    const auto& keys = setting("widget.local.tools/power:status.keys");
    TEST_CHECK(
        keys.control == pollen::Control::Text && keys.widget->secret && model.set(keys, std::string(R"(["one"])"))
    );
    TEST_CHECK(model.set(background, false) && store.save(model) && store.load(model));
    TEST_CHECK(model.get(precision) == pollen::Value{3} && model.get(background) == pollen::Value{false});
    TEST_CHECK(server.overrides.at("widget").at(a).at("background") == false);
    TEST_CHECK(server.overrides.at("widget").at(a).at("aliases").at("red") == "bad");
    TEST_CHECK(server.overrides.at("widget").at(a).at("keys") == json::array({"one"}));
    model.selectWidget(b);
    TEST_CHECK(!model.isVisible(precision) && model.get(precision) == pollen::Value{1});
    TEST_CHECK(model.get(background) == pollen::Value{true});
    model.selectWidget(a);
    model.resetField(background);
    TEST_CHECK(
        store.save(model) && model.get(background) == pollen::Value{true} && model.get(precision) == pollen::Value{3}
    );
    model.setMonitors({{.name = "HDMI-A-1"}});
    model.selectMonitorScope("HDMI-A-1");
    TEST_CHECK(model.set(precision, 2) && model.set(background, false) && store.save(model));
    const auto& scoped = server.overrides.at("bar").at("bottom").at("monitor").at("HDMI-A-1");
    TEST_CHECK(scoped.at("widget").at(a) == json::parse(R"({"precision":2,"background":false})"));
    TEST_CHECK(model.get(precision) == pollen::Value{2} && model.get(background) == pollen::Value{false});
    model.resetWidget();
    TEST_CHECK(store.save(model) && !server.overrides.at("bar").at("bottom").contains("monitor"));
    model.selectMonitorScope("");
    TEST_CHECK(model.get(precision) == pollen::Value{3} && model.get(background) == pollen::Value{true});
    auto generation = pollen::widgetCatalog();
    server.widgetTypes.erase(server.widgetTypes.end() - 1);
    server.overrides.erase("bar");
    server.overrides.erase("widget");
    TEST_CHECK(store.load(model));
    TEST_CHECK(precision.title() == "Decimals" && generation != pollen::widgetCatalog());
  }

  {
    server.pluginTypes = json::parse(R"([
      {"type":"pollen/translator","label":"Translator","icon":"language","fields":[
        {"key":"provider","control":"select","default":"google","options":[{"value":"google"},{"value":"deepl"}]},
        {"key":"deepl_api_key","control":"string","secret":true,"default":"",
         "visible_when":{"any":[{"key":"provider","values":["deepl"]}]}},
        {"key":"type","control":"string","default":"plain"},
        {"key":"color","control":"color","default":"primary","inherits_from_bar":true},
        {"key":"debounce","control":"int","min":0,"max":900,"default":300}]},
      {"type":"local.tools/power","fields":[{"key":"unit","control":"string","default":"W"}]}])");
    server.base["plugin_settings"]["pollen/translator"]["debounce"] = 200;
    server.overrides["plugin_settings"]["pollen/other"]["kept"] = true;
    TEST_CHECK(store.load(model) && model.pluginTypes.size() == 2 && model.pluginTypes[0].label == "Translator");
    const auto field = [](std::string_view key) -> const pollen::Setting& {
      return setting("plugin_settings.pollen/translator." + std::string(key));
    };
    const auto saved = [&] -> const json& { return server.overrides.at("plugin_settings"); };
    TEST_CHECK(!model.isVisible(field("deepl_api_key")) && !model.changed(field("debounce")));
    TEST_CHECK(model.get(field("debounce")) == pollen::Value{200} && field("color").inheritsFrom.empty());
    TEST_CHECK(!model.set(field("provider"), std::string("bing")) && !model.set(field("debounce"), 901));
    TEST_CHECK(model.set(field("provider"), std::string("deepl")) && model.isVisible(field("deepl_api_key")));
    TEST_CHECK(model.set(field("deepl_api_key"), std::string("k")) && model.set(field("type"), std::string("rich")));
    TEST_CHECK(model.set(field("debounce"), 250) && store.save(model) && store.load(model));
    TEST_CHECK(
        saved().at("pollen/translator")
        == json::parse(R"({"provider":"deepl","deepl_api_key":"k","type":"rich","debounce":250})")
    );
    TEST_CHECK(model.get(field("debounce")) == pollen::Value{250} && model.changed(field("debounce")));
    model.resetField(field("debounce"));
    TEST_CHECK(model.get(field("debounce")) == pollen::Value{200} && store.save(model));
    TEST_CHECK(!saved().at("pollen/translator").contains("debounce") && !model.changed(field("debounce")));

    // Another program's edit to the same setting wins until the user reloads.
    TEST_CHECK(model.set(field("type"), std::string("mine")));
    server.overrides["plugin_settings"]["pollen/translator"]["type"] = "theirs";
    TEST_CHECK(!store.save(model) && saved().at("pollen/translator").at("type") == "theirs");
    TEST_CHECK(store.load(model) && model.get(field("type")) == pollen::Value{"theirs"});

    const auto& dotted = setting("plugin_settings.local.tools/power.unit");
    TEST_CHECK(!model.supported(dotted) && !model.set(dotted, std::string("kW")));
    TEST_CHECK(saved().at("pollen/other").at("kept") == true);
    server.pluginTypes = json::array();
    server.base.erase("plugin_settings");
    server.overrides.erase("plugin_settings");
    TEST_CHECK(store.load(model) && model.pluginTypes.empty());
  }

  // A named monitor can use a different match. Never materialize the daemon's inherited fields.
  server.base["bar"] = json::parse(R"({
    "order":["top","work"],"top":{},"work":{"thickness":42,"monitor":{"desk":{"match":"DP-1","enabled":false}}}
  })");
  server.base["widget"]["local"] = {{"type", "clock"}, {"format", "%H"}};
  TEST_CHECK(store.load(model));
  model.selectBar(1);
  TEST_CHECK(!model.deleteBar() && !model.renameBar("renamed"));
  TEST_CHECK(model.get("bar.thickness") == pollen::Value{42} && !model.changed(setting("bar.thickness")));
  model.setMonitors({{.name = "desk"}, {.name = "DP-2"}});
  model.selectMonitorScope("desk");
  TEST_CHECK(model.monitorScope().empty());
  model.selectMonitorScope("DP-2");
  TEST_CHECK(model.resetPage("bars") && !model.barsPending());
  model.selectWidget("local");
  TEST_CHECK(model.set(setting("widget.clock.format"), std::string("%M")) && store.save(model));
  TEST_CHECK(model.monitorScope() == "DP-2" && !server.overrides.contains("widget"));
  TEST_CHECK(
      server.overrides.at("bar").at("work").at("monitor")
      == json::parse(R"({"DP-2":{"match":"DP-2","widget":{"local":{"format":"%M"}}}})")
  );
  model.removeMonitorOverride();
  TEST_CHECK(store.save(model) && !server.overrides.contains("bar"));
  model.selectMonitorScope("DP-1");
  TEST_CHECK(model.inherited(setting("bar.thickness")) && model.set(setting("bar.thickness"), 51));
  server.rejectWrites = true;
  TEST_CHECK(!store.save(model) && model.barsPending());
  TEST_CHECK(store.refresh(model, store.read().value()) == false);
  server.rejectWrites = false;
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides.at("bar").at("work").at("monitor") == json::parse(R"({"desk":{"thickness":51}})"));
  model.removeMonitorOverride();
  TEST_CHECK(model.monitorScope() == "DP-1" && !model.barsPending());
  TEST_CHECK(model.resetPage("bars") && store.save(model));
  TEST_CHECK(model.get("bar.thickness") == pollen::Value{42} && model.get("bar.enabled") == pollen::Value{false});
  model.selectMonitorScope("");
  TEST_CHECK(model.set(setting("bar.thickness"), 34) && store.save(model));
  TEST_CHECK(model.resetPage("bars") && store.save(model));
  TEST_CHECK(model.get("bar.thickness") == pollen::Value{42});
  TEST_CHECK(model.set(setting("bar.thickness"), 45));
  server.overrides["bar"]["work"]["thickness"] = 50;
  TEST_CHECK(!store.save(model) && model.get("bar.thickness") == pollen::Value{45});
  TEST_CHECK(store.load(model) && model.get("bar.thickness") == pollen::Value{50});
  TEST_CHECK(!model.set(setting("bar.margin_ends"), std::string("50%")));
  TEST_CHECK(!model.set(setting("bar.margin_ends"), std::string("px")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("49%")) && store.save(model));
  TEST_CHECK(model.set(setting("bar.start"), pollen::StringList{"local"}) && store.save(model));
  model.selectWidget("local");
  TEST_CHECK(model.set(setting("widget.clock.format"), std::string("%M")) && store.save(model));
  model.resetWidget();
  TEST_CHECK(store.save(model) && model.get("widget.clock.format") == pollen::Value{"%H"});

  // A gesture reset removes only its override, revealing the next layer without copying defaults.
  server.base["bar"]["work"]["actions"]["left"] = "panel-toggle launcher";
  server.base["widget"]["local"]["actions"]["middle"] = "panel-toggle clipboard";
  TEST_CHECK(store.load(model));
  model.selectWidget("local");
  TEST_CHECK(model.widgetActions.commands.at("panel-toggle").required);
  TEST_CHECK(model.mouseBinding("left").inherited == "panel-toggle launcher");
  TEST_CHECK(model.mouseBinding("middle").inherited == "panel-toggle clipboard");
  TEST_CHECK(model.mouseBinding("scroll_up").inherited == "volume-up");
  TEST_CHECK(model.mouseBinding("right").reserved && !model.setMouseAction("right", "none"));
  TEST_CHECK(model.setMouseAction("left", "none") && model.setMouseAction("middle", "exec echo 'a b'"));
  TEST_CHECK(store.save(model) && model.mouseBinding("left").custom == "none");
  TEST_CHECK(model.setMouseAction("left", {}) && store.save(model));
  TEST_CHECK(server.overrides.at("widget").at("local").at("actions") == json::parse(R"({"middle":"exec echo 'a b'"})"));
  TEST_CHECK(
      model.mouseBinding("left").custom.empty() && model.mouseBinding("left").inherited == "panel-toggle launcher"
  );
  model.resetWidget();
  TEST_CHECK(store.save(model) && model.mouseBinding("middle").custom.empty());
  TEST_CHECK(model.mouseBinding("middle").inherited == "panel-toggle clipboard");

  // File and GUI layers use the table key. Selection and dynamic actions use the connector.
  server.base["bar"]["work"]["monitor"]["desk"]["widget"]["local"] =
      json::parse(R"({"format":"%S","actions":{"middle":"panel-toggle launcher"}})");
  TEST_CHECK(store.load(model));
  model.selectWidget("local");
  TEST_CHECK(model.setMouseAction("left", "none") && store.save(model));
  model.selectMonitorScope("DP-1");
  const auto& format = setting("widget.clock.format");
  TEST_CHECK(model.get(format) == pollen::Value{"%S"} && !model.changed(format));
  TEST_CHECK(model.mouseBinding("left").inherited == "none");
  TEST_CHECK(model.mouseBinding("middle").inherited == "panel-toggle launcher");
  TEST_CHECK(model.mouseBinding("scroll_up").inherited == "volume-down");
  TEST_CHECK(model.set(format, std::string("%M")) && model.setMouseAction("middle", "none") && store.save(model));
  TEST_CHECK(
      server.overrides.at("bar").at("work").at("monitor")
      == json::parse(R"({"desk":{"widget":{"local":{"format":"%M","actions":{"middle":"none"}}}}})")
  );
  TEST_CHECK(model.get(format) == pollen::Value{"%M"} && model.mouseBinding("middle").custom == "none");
  auto& deskActions = server.overrides["bar"]["work"]["monitor"]["desk"]["widget"]["local"]["actions"];
  deskActions["right"] = "reserved";
  deskActions["unknown"] = "custom";
  TEST_CHECK(store.load(model));
  model.resetWidget();
  TEST_CHECK(model.get(format) == pollen::Value{"%S"} && store.save(model));
  TEST_CHECK(deskActions == json::parse(R"({"right":"reserved","unknown":"custom"})"));
  TEST_CHECK(model.mouseBinding("middle").inherited == "panel-toggle launcher");
  model.selectMonitorScope("");
  TEST_CHECK(model.get(format) == pollen::Value{"%H"} && model.mouseBinding("left").custom == "none");

  // Empty bar space has its own defaults and ignores the actions of widgets and of the whole bar.
  {
    constexpr auto space = pollen::ActionTarget::EmptySpace;
    const auto binding = [&](std::string_view gesture) { return model.mouseBinding(gesture, space); };
    server.base["bar"]["work"]["empty_space"]["actions"]["middle"] = "panel-toggle clipboard";
    TEST_CHECK(store.load(model));
    TEST_CHECK(binding("left").inherited.empty() && binding("right").inherited == "panel-toggle control-center home");
    TEST_CHECK(binding("middle").inherited == "panel-toggle clipboard");
    TEST_CHECK(model.setMouseAction("left", "volume-up", space) && model.setMouseAction("right", "none", space));
    TEST_CHECK(store.save(model) && store.load(model) && binding("right").custom == "none");
    const auto& work = server.overrides.at("bar").at("work");
    TEST_CHECK(work.at("empty_space").at("actions") == json::parse(R"({"left":"volume-up","right":"none"})"));

    model.selectMonitorScope("DP-1");
    TEST_CHECK(binding("left").inherited == "volume-up" && binding("left").custom.empty());
    TEST_CHECK(model.setMouseAction("left", "none", space) && store.save(model) && store.load(model));
    TEST_CHECK(work.at("monitor").at("desk").at("empty_space").at("actions") == json::parse(R"({"left":"none"})"));
    TEST_CHECK(binding("left").custom == "none" && model.changedCount("bars") > 0);
    TEST_CHECK(model.resetPage("bars") && store.save(model) && binding("left").custom.empty());

    // A display that Settings added goes away with its last action.
    model.selectMonitorScope("DP-2");
    TEST_CHECK(model.setMouseAction("middle", "none", space) && store.save(model) && store.load(model));
    TEST_CHECK(work.at("monitor").at("DP-2").at("match") == "DP-2");
    TEST_CHECK(model.setMouseAction("middle", {}, space) && store.save(model));
    TEST_CHECK(!work.contains("monitor") || !work.at("monitor").contains("DP-2"));

    model.selectMonitorScope("");
    TEST_CHECK(model.resetPage("bars") && store.save(model) && store.load(model));
    TEST_CHECK(binding("left").custom.empty() && binding("right").inherited == "panel-toggle control-center home");
  }

  constexpr auto left = "control_center.home_left", right = "control_center.home_right";
  server.base["control_center"]["home_left"] = {"media", "test/missing:control"};
  server.base["control_center"]["home_right"] = {"volume", "tile:media"};
  TEST_CHECK(store.load(model) && model.homeControls.empty());
  server.homeControls = json::parse(R"([
    {"id":"media","label":"Media","icon":"disc","presentation":"card","available":true},
    {"id":"media","label":"Duplicate","icon":"disc","presentation":"tile","available":true},
    {"id":"tile:media","label":"Player","icon":"disc","presentation":"tile","available":false},
    {"id":"unknown","label":"Unknown","icon":"disc","presentation":"button","available":true},
    {"id":"bad","label":3,"icon":"disc","presentation":"card","available":true}, null
  ])");
  TEST_CHECK(store.refresh(model, store.read().value()).value());
  TEST_CHECK(model.homeControls.size() == 2);
  TEST_CHECK(model.homeControls[0].label == "Media" && !model.homeControls[0].tile && model.homeControls[0].available);
  TEST_CHECK(model.homeControls[1].tile && !model.homeControls[1].available);
  const pollen::StringList moved{"test/missing:control", "volume", "media", "tile:media"};
  TEST_CHECK(model.setHomeLayout(moved, {}));
  const int before = server.writes;
  server.rejectWrites = true;
  TEST_CHECK(!store.save(model) && model.get(left) == pollen::Value{moved});
  server.rejectWrites = false;
  TEST_CHECK(store.save(model) && server.writes == before + 1);
  TEST_CHECK(server.overrides["control_center"]["home_left"] == moved);
  TEST_CHECK(server.overrides["control_center"]["home_right"] == json::array());
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopened.get(left) == model.get(left) && reopened.get(right) == model.get(right));
  TEST_CHECK(model.setHomeLayout({"media"}, {}));
  server.overrides["control_center"]["home_right"] = {"clock"};
  const auto conflict = store.save(model);
  TEST_CHECK(!conflict && conflict.error() == "Desktop setting changed: control_center.home_right");
  TEST_CHECK(server.overrides["control_center"]["home_left"] == moved);
  TEST_CHECK(store.load(model) && model.get(left) == pollen::Value{moved});
  TEST_CHECK(model.setHomeLayout(moved, {}));
  server.base["control_center"]["home_left"] = {"calendar"};
  TEST_CHECK(!store.save(model));
  TEST_CHECK(store.load(model) && model.resetPage("control-center") && store.save(model));
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopened.get(left) == pollen::Value{pollen::StringList{"calendar"}});
  TEST_CHECK(reopened.get(right) == pollen::Value{pollen::StringList({"volume", "tile:media"})});

  // Reordering session actions or switching sources must keep fields Settings does not edit.
  server.base["shell"]["session"]["actions"] =
      json::parse(R"([{"action":"lock","shortcut":"L"},{"action":"logout","countdown_seconds":7}])");
  server.base["plugins"]["source"] = json::parse(
      R"([{"name":"official","kind":"git","location":"one"},
          {"name":"local","kind":"path","enabled":false,"location":"two"}])"
  );
  TEST_CHECK(store.load(model));
  TEST_CHECK(model.get("plugins.source") == pollen::Value{pollen::StringList{"official"}});
  auto expectedSources = server.base["plugins"]["source"];
  TEST_CHECK(store.pluginSources() == expectedSources);
  TEST_CHECK(model.set(setting("shell.session.actions"), pollen::StringList{"Log out", "Lock"}));
  TEST_CHECK(model.set(setting("plugins.source"), pollen::StringList{"local"}));
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides["shell"]["session"]["actions"][1]["shortcut"] == "L");
  TEST_CHECK(server.overrides["shell"]["session"]["actions"][0]["countdown_seconds"] == 7);
  expectedSources[0]["enabled"] = false;
  expectedSources[1]["enabled"] = true;
  TEST_CHECK(server.overrides["plugins"]["source"] == expectedSources);
  TEST_CHECK(store.pluginSources() == expectedSources);
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopenedStore.pluginSources() == expectedSources);
  TEST_CHECK(reopened.get("plugins.source") == pollen::Value{pollen::StringList{"local"}});
  TEST_CHECK(reopened.get("shell.session.actions") == model.get("shell.session.actions"));

  {
    using pollen::StringList;
    server.base["bar"] = json::parse(R"({
      "order":["top","work"],"top":{"center":["screen_recorder","group:g"],"group":[{"id":"g","members":["screen_recorder_5"]}]},
      "work":{}
    })");
    server.base["widget"]["screen_recorder_4"] = {{"type", "screen_recorder"}};
    server.overrides =
        json::parse(R"({"bar":{"work":{"monitor":{"desk":{"match":"DP-1","start":["screen_recorder_6"]}}}}})");
    auto& widgets = server.overrides["widget"];
    for (const auto* name :
         {"screen_recorder_2", "screen_recorder_3", "screen_recorder_4", "screen_recorder_5", "screen_recorder_6",
          "custom"}) {
      widgets[name] = {{"type", "screen_recorder"}, {"show_tooltip", false}};
    }
    TEST_CHECK(store.load(model));
    model.selectBar(0);
    model.selectWidget("screen_recorder");
    TEST_CHECK(model.set(setting("widget.screen_recorder.show_tooltip"), false) && store.save(model));
    TEST_CHECK(widgets.contains("screen_recorder_2") && widgets.contains("screen_recorder_3"));
    const auto reused = model.addWidget("screen_recorder");
    TEST_CHECK(reused == "screen_recorder_2");
    TEST_CHECK(model.set(setting("bar.end"), StringList{reused}) && store.save(model));
    TEST_CHECK(widgets.at(reused) == json::parse(R"({"type":"screen_recorder"})"));
    TEST_CHECK(!widgets.contains("screen_recorder_3"));
    for (const auto* name : {"screen_recorder_4", "screen_recorder_5", "screen_recorder_6", "custom"}) {
      TEST_CHECK(widgets.at(name).at("show_tooltip") == false);
    }
    model.selectWidget(reused);
    TEST_CHECK(model.set(setting("widget.screen_recorder.show_tooltip"), false));
    TEST_CHECK(model.moveWidget("bar.end", 0, "bar.start", 0) && store.save(model));
    TEST_CHECK(widgets.at(reused).at("show_tooltip") == false);
    TEST_CHECK(model.addBar("private"));
    const auto extra = model.addWidget("screen_recorder");
    TEST_CHECK(model.set(setting("bar.center"), StringList{extra}) && store.save(model));
    model.selectBar(1);
    model.selectMonitorScope("DP-1");
    model.selectWidget(extra);
    TEST_CHECK(model.set(setting("widget.screen_recorder.show_tooltip"), false) && store.save(model));
    model.selectBar(2);
    TEST_CHECK(model.deleteBar() && store.save(model) && !widgets.contains(extra));
    TEST_CHECK(!server.overrides.at("bar").at("work").at("monitor").at("desk").contains("widget"));
    model.selectBar(0);
    TEST_CHECK(model.set(setting("bar.start"), StringList{}));
    server.overrides["bar"]["work"]["end"] = StringList{reused};
    TEST_CHECK(!store.save(model) && widgets.contains(reused));
  }

  {
    using pollen::StringList;
    server.base["bar"] = json::parse(R"({"order":["top"],"top":{
      "start":["clock","volume","battery","group:g"],
      "group":[{"id":"g","members":["tray","network"],"accordion_duration":0,"accordion_delay_ms":375}],
      "monitor":{"desk":{"match":"DP-1","end":["clock","battery"],"widget_background":{"border_color":"primary","padding":9}}}
    }})");
    server.overrides = json::object();
    TEST_CHECK(store.load(model));
    model.selectBar(0);
    TEST_CHECK(!model.groupWidgets("bar.start", {}));
    TEST_CHECK(!model.groupWidgets("bar.start", {0, 3}));
    TEST_CHECK(!model.groupWidgets("bar.start", {0, 4}));
    const int previousWrites = server.writes;
    TEST_CHECK(model.groupWidgets("bar.start", {0, 2}) && store.save(model));
    TEST_CHECK(server.writes == previousWrites + 1);
    const auto token = std::get<StringList>(model.get("bar.start")).at(0);
    TEST_CHECK(model.group(token) && !model.group(token)->towardStart);
    TEST_CHECK(model.group(token)->members == (StringList{"clock", "battery"}));
    TEST_CHECK(model.groupWidgets("bar.start", {1}, token) && store.save(model));
    TEST_CHECK(model.moveWidget("bar.start", 0, "bar.center", 0) && store.save(model));
    TEST_CHECK(model.group(token)->members == (StringList{"clock", "battery", "volume"}));
    TEST_CHECK(model.ungroup("bar.center", 0, 1) && store.save(model));
    TEST_CHECK(std::get<StringList>(model.get("bar.center")).at(1) == "battery");
    const auto* original = model.group("group:g");
    TEST_CHECK(original && original->duration == 0 && original->delay == 375);
    model.selectMonitorScope("DP-1");
    TEST_CHECK(model.groupWidgets("bar.end", {0}) && store.save(model));
    const auto single = std::get<StringList>(model.get("bar.end")).front();
    TEST_CHECK(model.group(single) && model.group(single)->members == StringList{"clock"});
    TEST_CHECK(model.group(single)->backgroundEnabled && !model.group(single)->padding && !model.group(single)->border);
    TEST_CHECK(model.get("bar.widget_background.padding") == pollen::Value{9});
    auto* styled = model.editGroup(single);
    TEST_CHECK(styled);
    styled->border = "";
    styled->padding = 0;
    TEST_CHECK(store.save(model) && store.load(model));
    TEST_CHECK(model.group(single) && model.group(single)->border == "" && model.group(single)->padding == 0);
    model.editGroup(single)->padding.reset();
    TEST_CHECK(store.save(model));
    const auto& desk = server.overrides.at("bar").at("top").at("monitor").at("desk");
    TEST_CHECK(desk.at("group").at(2).at("accordion_direction") == "start");
    TEST_CHECK(desk.at("group").at(2).at("background") == json::parse(R"({"border_color":""})"));
    TEST_CHECK(!desk.at("group").at(0).contains("background"));
    TEST_CHECK(desk.at("group").at(0).at("accordion_delay_ms") == 375);
    TEST_CHECK(model.resetPage("bars") && store.save(model));
    TEST_CHECK(model.get("bar.end") == (pollen::Value{StringList{"clock", "battery"}}));
    TEST_CHECK(model.ungroup("bar.center", 0) && store.save(model));
    TEST_CHECK(std::get<StringList>(model.get("bar.center")).at(0) == "clock");
    model.selectMonitorScope("");
    TEST_CHECK(model.group(token) && model.group(token)->members == (StringList{"clock", "volume"}));
    model.selectMonitorScope("DP-1");
    auto* localGroup = model.editGroup("group:g");
    TEST_CHECK(localGroup);
    localGroup->spacing = 3;
    TEST_CHECK(store.save(model));
    model.selectMonitorScope("");
    TEST_CHECK(model.set(setting("bar.start"), StringList{"network", "volume", "tray", "group:g"}));
    TEST_CHECK(model.groupWidgets("bar.start", {0, 1}) && store.save(model));
    const auto shared = std::get<StringList>(model.get("bar.start")).front();
    model.selectMonitorScope("DP-1");
    TEST_CHECK(model.group(shared) && model.group(shared)->members == (StringList{"network", "volume"}));
    TEST_CHECK(model.group("group:g")->spacing == 3);
    model.selectMonitorScope("");
    TEST_CHECK(model.set(setting("bar.center"), StringList{"clock", "network", "tray", "volume"}));
    TEST_CHECK(model.groupWidgets("bar.center", {0, 1}));
    TEST_CHECK(model.group(std::get<StringList>(model.get("bar.center")).front())->towardStart);
    TEST_CHECK(model.groupWidgets("bar.center", {1, 2}));
    TEST_CHECK(!model.group(std::get<StringList>(model.get("bar.center")).back())->towardStart);
  }

  // Every desktop token table is a bijection with its choices.
  for (const pollen::Setting& field : pollen::settings()) {
    if (field.storage != pollen::Storage::Desktop) {
      continue;
    }
    for (const auto& [label, wire] : field.desktop.tokens) {
      TEST_CHECK(std::ranges::contains(field.choices, label) && !wire.empty());
    }
    for (const auto& choice : field.choices) {
      pollen::Value item = std::holds_alternative<pollen::StringList>(field.initial)
          ? pollen::Value{pollen::StringList{choice}}
          : pollen::Value{choice};
      const auto wire = pollen::configValue(field, item);
      TEST_CHECK(wire && pollen::displayValue(field, *wire) == item);
    }
  }

  return 0;
}
