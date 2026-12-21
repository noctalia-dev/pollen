#include "backends/desktop/store.h"
#include "model/model.h"
#include "test_check.h"

#include <cstdio>
#include <filesystem>

using namespace pollen;

// The desktop IPC test owns the temporary server. Never use the session socket.
int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  const std::filesystem::path dir(argv[1]);
  const auto socket = (dir / "pollen-desktop.sock").string();
  ::setenv("POLLEN_DESKTOP_SOCKET", socket.c_str(), 1);
  desktop::Store store(socket);
  TEST_CHECK(store.read().value().path == (dir / "state/pollen/pollen.toml").string());
  Model model;
  TEST_CHECK(store.load(model));
  const auto save = [&] {
    const auto result = store.save(model);
    if (!result) {
      std::fprintf(stderr, "%s\n", result.error().c_str());
    }
    TEST_CHECK(result && !model.barsPending());
  };
  // Adding a bar must retain the implicit default, including after a reload.
  TEST_CHECK(model.addBar("side"));
  TEST_CHECK(model.set(setting("bar.position"), std::string("Left")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("12%")));
  TEST_CHECK(model.set(setting("bar.auto_hide_mode"), std::string("Smart")));
  TEST_CHECK(model.set(setting("bar.background_opacity"), 61));
  TEST_CHECK(model.set(setting("bar.border_width"), 15));
  TEST_CHECK(model.set(setting("bar.dead_zone.click_through"), true));
  TEST_CHECK(model.set(setting("bar.capsule"), true));
  TEST_CHECK(model.set(setting("bar.capsule_radius"), std::optional(7)));
  TEST_CHECK(model.set(setting("bar.capsule_fill"), std::string("primary")));
  TEST_CHECK(model.set(setting("bar.radius"), 18));
  TEST_CHECK(model.set(setting("bar.radius_bottom_left"), 3));
  save();
  TEST_CHECK(store.load(model) && model.bars().size() == 2 && model.selectedBar() == 1);
  const auto side = store.read()->effective.at("bar").at("side");
  TEST_CHECK(side.at("position") == "left" && side.at("margin_ends") == "12%");
  TEST_CHECK(side.at("smart_auto_hide") == true && side.at("auto_hide") == false);
  TEST_CHECK(side.at("dead_zone").at("click_through") == true);
  TEST_NEAR(side.at("background_opacity").get<double>(), 0.61, 0.0001);
  TEST_CHECK(side.at("border_width") == 1.5 && side.at("capsule_radius") == 7);
  TEST_CHECK(model.get("bar.radius_top_left") == Value{18} && model.get("bar.radius_bottom_left") == Value{3});
  TEST_CHECK(model.get("bar.capsule_fill") == Value{"primary"});
  TEST_CHECK(model.addMonitorOverride(false, "DP-1"));
  TEST_CHECK(model.set(setting("bar.auto_hide_mode"), std::string("On")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("24px")));
  TEST_CHECK(model.set(setting("bar.font_weight"), 700));
  save();
  TEST_CHECK(model.inherited(setting("bar.position")) && model.get("bar.position") == Value{"Left"});
  TEST_CHECK(model.get("bar.auto_hide_mode") == Value{"On"} && model.get("bar.font_weight") == Value{700});
  TEST_CHECK(store.read()->overrides.at("bar").at("side").at("monitor").at("DP-1").at("margin_ends") == 24);
  model.resetInherited(setting("bar.auto_hide_mode"));
  save();
  TEST_CHECK(model.get("bar.auto_hide_mode") == Value{"Smart"} && model.inherited(setting("bar.auto_hide_mode")));
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.monitorScope(false) == "DP-1" && model.get("bar.margin_ends") == Value{"12%"});
  model.removeMonitorOverride(false);
  TEST_CHECK(model.moveWidget("bar.center", 0, "bar.start", 0));
  const auto clock = model.addWidget("clock");
  TEST_CHECK(model.set(setting("bar.center"), StringList{clock}));
  save();
  TEST_CHECK(model.get("bar.center") == Value{StringList{clock}} && model.widgetType(clock) == "clock");
  TEST_CHECK(std::get<StringList>(model.get("bar.start")).front() == "clock");
  model.selectWidget(clock);
  TEST_CHECK(model.get("widget.common.capsule") == Value{true});
  TEST_CHECK(model.set(setting("widget.clock.timezone"), std::string("Europe/Berlin")));
  TEST_CHECK(model.set(setting("widget.common.font_weight"), std::string("700")));
  TEST_CHECK(model.set(setting("widget.common.scale"), 125));
  save();
  TEST_CHECK(store.load(model) && model.selectedWidget() == clock);
  TEST_CHECK(model.get("widget.clock.timezone") == Value{"Europe/Berlin"});
  TEST_CHECK(model.get("widget.common.font_weight") == Value{"700"});
  TEST_CHECK(store.read()->overrides.at("widget").at(clock).at("scale") == 1.25);
  model.resetWidget();
  save();
  TEST_CHECK(model.widgetType(clock) == "clock" && model.get("widget.clock.timezone") == Value{""});
  TEST_CHECK(model.renameBar("left") && model.moveBar(-1));
  save();
  TEST_CHECK(model.selectedBar() == 0 && model.get("bar.position") == Value{"Left"});
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.bars().size() == 2 && model.surfaceProfile(false).name == "left");
  TEST_CHECK(model.get("bar.position") == Value{"Top"} && model.changedCount("bars") == 0);
  TEST_CHECK(model.deleteBar());
  save();
  TEST_CHECK(model.bars().size() == 1 && model.surfaceProfile(false).name == "default");

  TEST_CHECK(model.set(setting("shell.panel.transparency_mode"), std::string("Glass")));
  save();
  TEST_CHECK(store.read()->effective.at("shell").at("panel").at("transparency_mode") == "glass");

  // Exercise bounds and choices in batches, checking the daemon's effective values after normalization.
  for (std::size_t pass = 0;; ++pass) {
    Values expected;
    for (const auto& field : settings()) {
      if (field.storage != Storage::Desktop) {
        continue;
      }
      Value value;
      if (!field.choices.empty()) {
        if (pass >= field.choices.size()) {
          continue;
        }
        value = field.choices[pass];
      } else if (pass >= 2) {
        continue;
      } else if (std::holds_alternative<bool>(field.initial)) {
        value = pass == 0;
      } else if (std::holds_alternative<int>(field.initial)) {
        value = pass == 0 ? field.minimum : field.maximum;
      } else {
        value = pass == 0 ? std::string("Sans") : std::string{};
      }
      TEST_CHECK(model.set(field, value));
      expected.emplace(field.id, std::move(value));
    }
    if (expected.empty()) {
      break;
    }
    auto saved = store.save(model);
    if (!saved) {
      std::fprintf(stderr, "%s\n", saved.error().c_str());
    }
    TEST_CHECK(saved);
    Model reopened;
    TEST_CHECK(store.load(reopened));
    for (const auto& [key, value] : expected) {
      if (reopened.get(key) != value) {
        std::fprintf(stderr, "Desktop schema mismatch: %s\n", key.c_str());
      }
      TEST_CHECK(reopened.get(key) == value);
    }
  }
}
