#include "config/config_compare.h"
#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/widget_reorder.h"
#include "test_check.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

using nlohmann::json;

namespace {
  void checkPointerHideDelay() {
    BarConfig bar;
    for (const auto& [configured, effective] : {std::pair{0, 120}, {60, 120}, {500, 500}}) {
      bar.autoHideDelayMs = configured;
      TEST_CHECK(bar.pointerHideDelayMs() == effective);
    }
  }

  void checkIdleSuspend(ConfigService& config) {
    for (bool global : {false, true}) {
      const auto changed = config.applyOverridesJson(
          json{
              {"lockscreen.lock_before_suspend", global},
              {"idle.behavior.standard.action", "suspend"},
              {"idle.behavior.standard.timeout", 300},
              {"idle.behavior.secure.action", "suspend"},
              {"idle.behavior.secure.timeout", 400},
              {"idle.behavior.secure.lock_before_suspend", true},
              {"idle.behavior.unlocked.action", "suspend"},
              {"idle.behavior.unlocked.timeout", 500},
              {"idle.behavior.unlocked.locked_timeout", 45},
              {"idle.behavior.unlocked.lock_before_suspend", false}
          },
          nullptr, false
      );
      TEST_CHECK(changed);
      const auto& timers = changed->at("effective").at("idle").at("behavior");
      TEST_CHECK(timers.at("standard").at("action") == "lock_and_suspend");
      TEST_CHECK(timers.at("secure").at("action") == "lock_and_suspend");
      TEST_CHECK(timers.at("unlocked").at("action") == "suspend");
      TEST_CHECK(timers.at("unlocked").at("lock_before_suspend") == false);
      config.forceReload();
      TEST_CHECK(config.shouldLockBeforeSuspend() == global);
      const auto& rules = config.config().idle.behaviors;
      for (const auto& name : {"standard", "secure", "unlocked"}) {
        const auto rule = std::ranges::find(rules, name, &IdleBehaviorConfig::name);
        TEST_CHECK(rule != rules.end());
        const auto kind = resolveIdleBehaviorActions(*rule).idleAction.kind;
        if (rule->name == "unlocked") {
          TEST_CHECK(kind == IdleActionKind::Suspend && rule->lockedTimeoutSeconds == 45);
        } else {
          TEST_CHECK(kind == IdleActionKind::LockAndSuspend);
        }
      }
    }
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkBarCorners(ConfigService& config) {
    const auto scale = Style::cornerRadiusScale();
    Style::setCornerRadiusScale(0.0F);
    TEST_CHECK(config.applyOverridesJson(
        json{{"bar.default.radius_top_left", 7}, {"bar.default.radius_bottom_right", 0}}, nullptr, false
    ));
    TEST_CHECK(barCornerRadii(config.config().bars.front()) == Radii(7, 0, 0, 0));
    Style::setCornerRadiusScale(0.5F);
    TEST_CHECK(barCornerRadii(config.config().bars.front()) == Radii(7, 6, 0, 6));

    TEST_CHECK(config.applyOverridesJson(
        json{
            {"bar.default.radius", 12},
            {"bar.default.monitor.desk.radius", 9},
            {"bar.default.monitor.desk.radius_top_right", 0}
        },
        nullptr, false
    ));
    config.forceReload();
    auto bar = config.config().bars.front();
    TEST_CHECK(barCornerRadii(bar) == Radii(7, 12, 0, 12));
    TEST_CHECK(bar.monitorOverrides.size() == 1);
    pollen::desktop::config::applyBarMonitorOverride(bar, bar.monitorOverrides.front());
    TEST_CHECK(barCornerRadii(bar) == Radii(9, 0, 9, 9));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
    Style::setCornerRadiusScale(scale);
  }

  void checkWidgetBackgrounds(ConfigService& config) {
    using namespace pollen::desktop::config;
    const auto added = config.applyOverridesJson(
        json{
            {"bar.default.center", json::array({"group:time", "group:plain"})},
            {"bar.default.group",
             json::array(
                 {{{"id", "time"}, {"members", json::array({"clock"})}},
                  {{"id", "plain"},
                   {"members", json::array({"volume"})},
                   {"background", {{"border_color", ""}, {"padding", 0}, {"opacity", 0.5}}}}}
             )},
            {"bar.default.widget_background.enabled", false},
            {"bar.default.widget_background.color", "#123456"},
            {"bar.default.widget_background.border_color", "#abcdef"},
            {"bar.default.widget_background.border_width", 3},
            {"bar.default.widget_background.foreground", "#fedcba"},
            {"bar.default.widget_background.padding", 12},
            {"bar.default.widget_background.radius", 7},
            {"bar.default.widget_background.opacity", 0.75},
            {"widget.clock.background", true},
            {"bar.default.monitor.desk.widget_background.enabled", true},
            {"bar.default.monitor.desk.widget_background.color", "#654321"},
            {"bar.default.monitor.desk.widget_background.padding", 9},
            {"bar.default.monitor.desk.widget.clock.background", false}
        },
        nullptr, false
    );
    TEST_CHECK(added);
    config.forceReload();
    const auto& current = config.config();
    auto bar = current.bars.front();
    TEST_CHECK(bar.groups.size() == 2 && bar.monitorOverrides.size() == 1);
    const auto clock = resolveBarWidget(current, bar, "clock");
    const auto inherited = resolveBarWidget(current, bar, "volume");
    TEST_CHECK(!resolveWidgetBackground(bar, &inherited).enabled);
    auto expected = resolveWidgetBackground(bar, &clock);
    TEST_CHECK(expected.enabled && expected.fill == bar.widgetBackgroundColor);
    TEST_CHECK(expected.border && expected.borderWidth == 3 && expected.foreground);
    TEST_CHECK(expected.padding == 12 && expected.radius == 7 && expected.opacity == 0.75F);
    expected.group = "time";
    TEST_CHECK(resolveWidgetBackground(bar, nullptr, &bar.groups.front()) == expected);

    applyBarMonitorOverride(bar, bar.monitorOverrides.front());
    const auto localClock = resolveBarWidget(current, bar, "clock");
    TEST_CHECK(!resolveWidgetBackground(bar, &localClock).enabled);
    TEST_CHECK(resolveWidgetBackground(bar, &inherited).enabled);
    TEST_CHECK(bar.widgetBackgroundColor != expected.fill);
    expected.fill = bar.widgetBackgroundColor;
    expected.padding = 9;
    TEST_CHECK(
        resolveCommonWidgetOptions(bar, &localClock, "clock", bar.scale, &bar.groups.front()).background == expected
    );
    expected.group = "plain";
    expected.border.reset();
    expected.padding = 0;
    expected.opacity = 0.5F;
    TEST_CHECK(resolveWidgetBackground(bar, &inherited, &bar.groups.back()) == expected);
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void saveEdits(ConfigService& config) {
    const auto& desktop = config.config().desktopWidgets;
    TEST_CHECK(config.setDesktopWidgetsState(desktop, desktop));
    config.clearBarPreview();
  }

  void checkEditSession() {
    using namespace pollen::desktop::bar;
    ConfigService config;
    const auto original = config.config().desktopWidgets;
    auto draft = original;
    draft.grid.visible = !draft.grid.visible;
    const auto saved = config.configDumpJson().at("overrides");
    TEST_CHECK(addWidget(config, config.config().bars.front(), {1, 0}, "clock"));
    TEST_CHECK(addWidget(config, config.barPreview().bars.front(), {1, 0}, "clock"));
    TEST_CHECK(
        config.barPreview().bars.front().centerWidgets == std::vector<std::string>{"clock_3", "clock_2", "clock"}
    );
    config.forceReload();
    TEST_CHECK(config.configDumpJson().at("overrides") == saved);
    TEST_CHECK(config.clearBarPreview());
    TEST_CHECK(config.barPreview().bars == config.config().bars);

    TEST_CHECK(addWidget(config, config.config().bars.front(), {1, 0}, "clock"));
    TEST_CHECK(config.setOverride({"bar", "default", "center"}, std::vector<std::string>{"launcher"}));
    TEST_CHECK(!config.setDesktopWidgetsState(original, draft));
    TEST_CHECK(config.config().desktopWidgets == original);
    TEST_CHECK(config.barPreview().bars.front().centerWidgets.front() == "clock_2");
    TEST_CHECK(config.clearBarPreview());
    TEST_CHECK(config.barPreview().bars.front().centerWidgets.front() == "launcher");

    TEST_CHECK(addWidget(config, config.config().bars.front(), {1, 0}, "clock"));
    int reloads = 0;
    config.addReloadCallback([&] { ++reloads; });
    TEST_CHECK(config.setDesktopWidgetsState(original, draft));
    TEST_CHECK(reloads == 1);
    config.clearBarPreview();
    config.forceReload();
    TEST_CHECK(config.config().bars.front().centerWidgets == std::vector<std::string>{"clock", "launcher"});
    TEST_CHECK(config.config().desktopWidgets == draft);
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkWidgetMoves() {
    using pollen::desktop::bar::canMoveWidget;
    using pollen::desktop::bar::moveWidget;
    using pollen::desktop::config::applyBarMonitorOverride;
    using Lane = std::vector<std::string>;
    ConfigService config;
    const auto initial = config.applyOverridesJson(
        json{
            {"bar.default.start", json::array({"launcher", "hidden", "group:time", "volume"})},
            {"bar.default.center", json::array()},
            {"bar.default.end", json::array({"control-center"})},
            {"bar.default.group",
             json::array({{{"id", "time"}, {"members", json::array({"clock", "notifications"})}}})},
            {"widget.hidden.type", "clock"},
            {"widget.hidden.enabled", false},
            {"bar.default.monitor.desk.match", "HEADLESS-1"},
            {"bar.default.monitor.desk.padding", 9}
        },
        nullptr, false
    );
    TEST_CHECK(initial);
    auto resolved = config.config().bars.front();
    TEST_CHECK(resolved.monitorOverrides.size() == 1);
    applyBarMonitorOverride(resolved, resolved.monitorOverrides.front());
    const Lane start{"launcher", "hidden", "volume"};
    const Lane center{"group:time"};
    int reloads = 0;
    config.addReloadCallback([&] {
      if (++reloads == 1) {
        TEST_CHECK(config.config().bars.front().startWidgets == start);
        TEST_CHECK(config.config().bars.front().centerWidgets == center);
      }
    });
    TEST_CHECK(moveWidget(config, resolved, {{0, 2}, {1, 0}}));
    TEST_CHECK(reloads == 0);
    saveEdits(config);
    TEST_CHECK(reloads == 1);
    config.forceReload();
    auto expected = initial->at("overrides");
    expected["bar"]["default"]["start"] = start;
    expected["bar"]["default"]["center"] = center;
    TEST_CHECK(config.configDumpJson().at("overrides") == expected);
    TEST_CHECK(config.config().bars.front().startWidgets == start);
    TEST_CHECK(config.config().bars.front().centerWidgets == center);
    TEST_CHECK(moveWidget(config, config.config().bars.front(), {{0, 0}, {0, 3}}));
    saveEdits(config);
    TEST_CHECK(config.config().bars.front().startWidgets == Lane({"hidden", "volume", "launcher"}));
    TEST_CHECK(moveWidget(config, config.config().bars.front(), {{0, 2}, {0, 0}}));
    saveEdits(config);
    TEST_CHECK(config.config().bars.front().startWidgets == start);
    auto repeated = config.config().bars.front();
    repeated.startWidgets = {"launcher", "launcher"};
    repeated.endWidgets = {"launcher"};
    const auto reject = [&](shell::reorder::Move move) {
      TEST_CHECK(!canMoveWidget(repeated, move));
      TEST_CHECK(moveWidget(config, repeated, move));
    };
    reject({{0, 0}, {0, 1}});
    reject({{0, 0}, {0, 2}});
    reject({{0, 1}, {2, 0}});
    reject({{3, 0}, {0, 0}});
    reject({{0, 0}, {3, 0}});
    reject({{0, 2}, {1, 0}});
    reject({{0, 0}, {1, 2}});
    TEST_CHECK(config.configDumpJson().at("overrides") == expected);
    const auto local =
        config.applyOverridesJson(json{{"bar.default.monitor.desk.center", json::array()}}, nullptr, false);
    TEST_CHECK(local);
    resolved = config.config().bars.front();
    applyBarMonitorOverride(resolved, resolved.monitorOverrides.front());
    TEST_CHECK(resolved.centerWidgets.empty());
    TEST_CHECK(moveWidget(config, resolved, {{0, 2}, {1, 0}}));
    saveEdits(config);
    config.forceReload();
    expected = local->at("overrides");
    auto& desk = expected["bar"]["default"]["monitor"]["desk"];
    desk["start"] = json::array({"launcher", "hidden"});
    desk["center"] = json::array({"volume"});
    TEST_CHECK(config.configDumpJson().at("overrides") == expected);
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkBarEdits() {
    using namespace pollen::desktop::bar;
    using pollen::desktop::config::applyBarMonitorOverride;
    using Lane = std::vector<std::string>;
    ConfigService config;
    TEST_CHECK(config.applyOverridesJson(
        json{
            {"bar.default.start", Lane{"launcher", "hidden", "group:time"}},
            {"bar.default.center", Lane{"clock"}},
            {"bar.default.end", Lane{}},
            {"bar.default.group", json::array({{{"id", "time"}, {"members", Lane{"clock_2", "launcher"}}}})},
            {"widget.clock_2.type", "clock"},
            {"widget.hidden.type", "clock"},
            {"widget.hidden.enabled", false},
            {"bar.default.monitor.desk.padding", 8},
            {"bar.default.monitor.other.end", Lane{"clock_3", "group:time"}}
        },
        nullptr, false
    ));
    const auto resolved = [&](std::string_view monitor) {
      auto bar = config.config().bars.front();
      const auto it = std::ranges::find(bar.monitorOverrides, monitor, &BarMonitorOverride::name);
      TEST_CHECK(it != bar.monitorOverrides.end());
      applyBarMonitorOverride(bar, *it);
      return bar;
    };

    int reloads = 0;
    config.addReloadCallback([&] { ++reloads; });
    TEST_CHECK(addWidget(config, resolved("desk"), {3, 0}, "clock"));
    TEST_CHECK(addWidget(config, resolved("desk"), {0, 4}, "clock"));
    TEST_CHECK(removeWidget(config, resolved("desk"), {0, 3}));
    TEST_CHECK(reloads == 0);
    TEST_CHECK(addWidget(config, resolved("desk"), {0, 2}, "clock"));
    TEST_CHECK(reloads == 0);
    saveEdits(config);
    TEST_CHECK(reloads == 1);
    config.forceReload();
    const auto& shared = config.config().bars.front();
    TEST_CHECK(shared.startWidgets == Lane{"launcher", "hidden", "clock_4", "group:time"});
    TEST_CHECK(config.config().widgets.at("clock_4").type == "clock");
    TEST_CHECK(!config.hasOverride({"bar", "default", "monitor", "desk", "start"}));

    TEST_CHECK(config.applyOverridesJson(
        json{
            {"bar.default.monitor.desk.center", Lane{}},
            {"bar.default.monitor.desk.widget.clock_4.font.weight", 600},
            {"bar.default.end", Lane{"clock_4"}}
        },
        nullptr, false
    ));
    TEST_CHECK(addWidget(config, resolved("desk"), {1, 0}, "clock"));
    saveEdits(config);
    TEST_CHECK(resolved("desk").centerWidgets == Lane{"clock_5"});
    TEST_CHECK(config.config().bars.front().centerWidgets == Lane{"clock"});
    TEST_CHECK(removeWidget(config, resolved("desk"), {1, 0}));
    saveEdits(config);
    TEST_CHECK(resolved("desk").centerWidgets.empty());
    TEST_CHECK(!config.hasOverride({"widget", "clock_5"}));

    TEST_CHECK(removeWidget(config, config.config().bars.front(), {0, 2}));
    saveEdits(config);
    TEST_CHECK(config.hasOverride({"widget", "clock_4"}));
    const auto before = reloads;
    TEST_CHECK(removeWidget(config, config.config().bars.front(), {2, 0}));
    TEST_CHECK(reloads == before);
    saveEdits(config);
    TEST_CHECK(reloads == before + 1);
    config.forceReload();
    TEST_CHECK(!config.hasOverride({"widget", "clock_4"}));
    TEST_CHECK(!config.hasOverride({"bar", "default", "monitor", "desk", "widget", "clock_4"}));

    TEST_CHECK(removeWidget(config, config.config().bars.front(), {0, 2}));
    saveEdits(config);
    TEST_CHECK(config.config().bars.front().startWidgets == Lane{"launcher", "hidden"});
    TEST_CHECK(findBarGroup(resolved("other"), "time"));
    TEST_CHECK(config.hasOverride({"widget", "clock_2"}));
    TEST_CHECK(removeWidget(config, resolved("other"), {2, 1}));
    saveEdits(config);
    config.forceReload();
    TEST_CHECK(resolved("other").endWidgets == Lane{"clock_3"});
    TEST_CHECK(!config.hasOverride({"bar", "default", "group"}));
    TEST_CHECK(!config.hasOverride({"widget", "clock_2"}));
    TEST_CHECK(config.hasOverride({"widget", "hidden"}));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));

    const auto file = std::filesystem::path(std::getenv("XDG_CONFIG_HOME")) / "pollen/01-placement.toml";
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file) << "[bar.default]\ncenter = ['clock_2', 'clock_3']\n[widget.clock_2]\ntype = 'clock'\n";
    config.forceReload();
    TEST_CHECK(config.applyOverridesJson(
        json{{"widget.clock_2.timezone", "UTC"}, {"widget.clock_3.type", "clock"}}, nullptr, false
    ));
    TEST_CHECK(removeWidget(config, config.config().bars.front(), {1, 0}));
    TEST_CHECK(removeWidget(config, config.barPreview().bars.front(), {1, 0}));
    saveEdits(config);
    TEST_CHECK(config.config().bars.front().centerWidgets.empty());
    TEST_CHECK(config.hasOverride({"widget", "clock_2", "timezone"}));
    TEST_CHECK(config.hasOverride({"widget", "clock_3", "type"}));
    TEST_CHECK(std::filesystem::remove(file));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkMonitorWidgets(ConfigService& config) {
    using namespace pollen::desktop::config;
    const auto added = config.applyOverridesJson(
        json{
            {"widget.local.type", "clock"},
            {"widget.local.font.weight", 600},
            {"widget.local.actions.right", "none"},
            {"widget.local.actions.left", "panel-toggle launcher"},
            {"bar.default.monitor.external.match", "HDMI-A-1"},
            {"bar.default.monitor.external.widget.local.font.italic", true},
            {"bar.default.monitor.external.widget.local.actions.left", "none"},
            {"bar.default.monitor.external.widget.workspaces.enabled", false}
        },
        nullptr, false
    );
    TEST_CHECK(added);
    const auto& sparse = added->at("effective").at("bar").at("default").at("monitor").at("HDMI-A-1").at("widget");
    TEST_CHECK(sparse == added->at("overrides").at("bar").at("default").at("monitor").at("external").at("widget"));
    TEST_CHECK(!sparse.at("local").contains("type") && !sparse.at("local").at("font").contains("weight"));
    const auto before = config.config();
    auto bar = before.bars.front();
    TEST_CHECK(resolveBarWidget(before, bar, "workspaces").getBool("enabled", true));
    applyBarMonitorOverride(bar, bar.monitorOverrides.front());
    TEST_CHECK(bar.monitorName == "external" && !resolveBarWidget(before, bar, "workspaces").getBool("enabled", true));
    const auto widget = resolveBarWidget(before, bar, "local");
    TEST_CHECK(widget.type == "clock" && widget.getBool("font.italic") && widget.getDouble("font.weight") == 600);
    TEST_CHECK(widget.tables.at("actions").at("left") == "none" && widget.tables.at("actions").at("right") == "none");
    TEST_CHECK(
        !config.applyOverridesJson(json{{"bar.default.monitor.external.widget.local.type", "volume"}}, nullptr, false)
    );
    TEST_CHECK(
        !config.applyOverridesJson(json{{"bar.default.monitor.external.widget.local.format", false}}, nullptr, false)
    );
    TEST_CHECK(config.applyOverridesJson(
        nullptr, json::array({"bar.default.monitor.external.widget.local.actions.left"}), false
    ));
    TEST_CHECK(computeConfigChangeSet(before, config.config()).bars);
    TEST_CHECK(config.applyOverridesJson(json{{"widget.local.font.weight", 800}}, nullptr, false));
    bar = config.config().bars.front();
    applyBarMonitorOverride(bar, bar.monitorOverrides.front());
    const auto updated = resolveBarWidget(config.config(), bar, "local");
    TEST_CHECK(updated.getDouble("font.weight") == 800 && updated.getBool("font.italic"));
    TEST_CHECK(updated.tables.at("actions").at("left") == "panel-toggle launcher");
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }
} // namespace

void checkBarConfig(ConfigService& config) {
  checkPointerHideDelay();
  checkIdleSuspend(config);
  checkBarCorners(config);
  checkWidgetBackgrounds(config);
  checkMonitorWidgets(config);
  checkWidgetMoves();
  checkEditSession();
  checkBarEdits();
  const auto initial = config.configDumpJson();
  TEST_CHECK(!initial.at("base").contains("bar"));
  TEST_CHECK(initial.at("overrides").empty());
  const auto& bars = initial.at("effective").at("bar");

  // The no-op comparison and the first real edit must use the same implicit base.
  bool changed = false;
  TEST_CHECK(config.setOverride({"bar", "bottom", "fit_content"}, true, &changed) && !changed);
  TEST_CHECK(config.setOverride({"bar", "bottom", "fit_content"}, false, &changed) && changed);
  config.forceReload();
  const auto edited = config.configDumpJson();
  TEST_CHECK(!edited.at("base").contains("bar"));
  TEST_CHECK(edited.at("overrides").at("bar").size() == 1);
  auto expected = bars;
  expected["bottom"]["fit_content"] = false;
  TEST_CHECK(edited.at("effective").at("bar") == expected);
  TEST_CHECK(config.clearOverride({"bar", "bottom", "fit_content"}));
  TEST_CHECK(config.configDumpJson().at("overrides").empty());

  const auto added = config.applyOverridesJson(
      json{
          {"bar.order", json::array({"bottom", "extra", "default"})},
          {"bar.extra.position", "left"},
          {"bar.bottom.empty_space.actions.left", "panel-toggle launcher"},
          {"bar.bottom.empty_space.actions.right", "none"},
          {"bar.bottom.monitor.desk.empty_space.actions.left", "panel-toggle wallpaper"},
          {"bar.bottom.monitor.desk.fit_content", false}
      },
      nullptr, false
  );
  TEST_CHECK(added && added->at("effective")["bar"]["order"] == json::array({"bottom", "extra", "default"}));
  TEST_CHECK(added->at("effective")["bar"]["extra"]["start"].front() == "launcher");
  TEST_CHECK(added->at("effective")["bar"]["bottom"]["monitor"]["desk"]["fit_content"] == false);
  auto resolved = config.config().bars.front();
  TEST_CHECK(resolved.fitContent && resolved.monitorOverrides.size() == 1);
  pollen::desktop::config::applyBarMonitorOverride(resolved, resolved.monitorOverrides.front());
  TEST_CHECK(!resolved.fitContent);
  // A display overrides single gestures and keeps the bar's other ones.
  TEST_CHECK(resolved.emptySpace.actions.at("left") == "panel-toggle wallpaper");
  TEST_CHECK(resolved.emptySpace.actions.at("right") == "none");

  TEST_CHECK(
      config.applyOverridesJson(json{{"bar.order", json::array({"bottom"})}}, json::array({"bar.extra"}), false)
  );
  config.forceReload();
  TEST_CHECK(config.config().bars.size() == 1 && config.config().bars.front().position == "bottom");
  TEST_CHECK(config.applyOverridesJson(json{{"bar.order", json::array()}}, json::array({"bar.bottom"}), false));
  TEST_CHECK(config.config().bars.empty());
  const auto reset = config.applyOverridesJson(nullptr, nullptr, true);
  TEST_CHECK(reset && reset->at("effective").at("bar") == bars);

  const auto pins = config.applyOverridesJson(
      json{
          {"widget.dock.pinned", json::array({"a.desktop"})},
          {"widget.dock.workspace_label", "number"},
          {"widget.dock.workspace_label_badge", true},
          {"widget.dock.workspace_label_placement", "corner"},
          {"widget.dock.workspace_group_capsule", false},
          {"widget.dock_2.type", "dock"},
          {"widget.dock_2.pinned", json::array({"b.desktop"})}
      },
      nullptr, false
  );
  TEST_CHECK(pins);
  TEST_CHECK(config.setOverride({"widget", "dock", "pinned"}, std::vector<std::string>{"c.desktop"}));
  const auto widgets = config.configDumpJson().at("effective").at("widget");
  TEST_CHECK(widgets.at("dock").at("pinned") == json::array({"c.desktop"}));
  const auto& dock = widgets.at("dock");
  TEST_CHECK(dock.at("workspace_label") == "number" && dock.at("workspace_label_badge") == true);
  TEST_CHECK(dock.at("workspace_label_placement") == "corner" && dock.at("workspace_group_capsule") == false);
  TEST_CHECK(widgets.at("dock_2").at("pinned") == json::array({"b.desktop"}));
  // Turning a built-in idle timer on keeps its delay and action, and leaves the other timers in place.
  const auto idle = config.applyOverridesJson(json{{"idle.behavior.lock.enabled", true}}, nullptr, false);
  TEST_CHECK(idle);
  auto timers = initial.at("effective").at("idle").at("behavior");
  timers.at("lock").at("enabled") = true;
  TEST_CHECK(idle->at("effective").at("idle").at("behavior") == timers);
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock.appearance", "invalid"}}, nullptr, false));
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock.workspace_label_placement", "invalid"}}, nullptr, false));
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock_2.workspace_label", "invalid"}}, nullptr, false));
  TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
}
