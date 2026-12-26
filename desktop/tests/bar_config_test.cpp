#include "config/config_compare.h"
#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "test_check.h"

#include <algorithm>
#include <nlohmann/json.hpp>

using nlohmann::json;

namespace {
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
  checkIdleSuspend(config);
  checkWidgetBackgrounds(config);
  checkMonitorWidgets(config);
  const auto initial = config.configDumpJson();
  TEST_CHECK(!initial.at("base").contains("bar"));
  TEST_CHECK(initial.at("overrides").empty());
  const auto& bars = initial.at("effective").at("bar");
  TEST_CHECK(bars.at("order") == json::array({"default", "bottom"}));
  TEST_CHECK(bars.at("default").at("start") == json::array({"wallpaper", "workspaces"}));
  const auto& bottom = bars.at("bottom");
  TEST_CHECK(bottom.at("position") == "bottom" && bottom.at("fit_content") == true);
  TEST_CHECK(bottom.at("thickness") == 56 && bottom.at("scale") == 1.75);
  TEST_CHECK(bottom.at("margin_edge") == 8 && bottom.at("margin_ends") == 12);
  TEST_CHECK(bottom.at("reserve_space") == true && bottom.at("auto_hide") == false);
  TEST_CHECK(bottom.at("center") == json::array({"launcher", "dock"}));
  TEST_CHECK(bottom.at("start").empty() && bottom.at("end").empty());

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
  const auto& timers = idle->at("effective").at("idle").at("behavior");
  TEST_CHECK(timers.at("lock").at("enabled") == true && timers.at("lock").at("timeout") == 600);
  TEST_CHECK(timers.at("lock").at("action") == "lock");
  TEST_CHECK(timers.at("screen-off").at("enabled") == false && timers.at("screen-off").at("timeout") == 660);
  TEST_CHECK(timers.at("lock-and-suspend").at("timeout") == 900);
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock.appearance", "invalid"}}, nullptr, false));
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock.workspace_label_placement", "invalid"}}, nullptr, false));
  TEST_CHECK(!config.applyOverridesJson(json{{"widget.dock_2.workspace_label", "invalid"}}, nullptr, false));
  TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
}
