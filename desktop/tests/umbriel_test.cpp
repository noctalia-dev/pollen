#include "test_check.h"
#include "umbriel/desktop_state.h"

#include <nlohmann/json.hpp>

int main() {
  WaylandConnection wayland;
  umbriel::DesktopState state(wayland);
  int changes = 0;
  state.setKeyboardLayoutChangeCallback([&] { ++changes; });
  nlohmann::json layout{{"names", {"English", "French"}}, {"current_index", 1}};
  state.handleEvent("keyboard_layout", layout);
  state.handleEvent("keyboard_layout", layout);
  TEST_CHECK(changes == 1 && state.keyboardLayout()->currentName() == "French");
  state.handleEvent("keyboard_layout", nullptr);
  TEST_CHECK(changes == 2 && !state.keyboardLayout());
  state.handleEvent("keyboard_layout", layout);
  layout["current_index"] = 2;
  state.handleEvent("keyboard_layout", layout);
  TEST_CHECK(!state.keyboardLayout());

  int workspaceChanges = 0;
  state.setWorkspaceChangeCallback([&] { ++workspaceChanges; });
  nlohmann::json workspace{{"id", "42"},     {"index", 1},       {"output", "DP-1"},  {"name", "main"},
                           {"active", true}, {"focused", false}, {"occupied", false}, {"urgent", false}};
  state.handleEvent("workspaces", nlohmann::json::array({workspace}));
  workspace["focused"] = true;
  state.handleEvent("workspaces", nlohmann::json::array({workspace}));
  state.handleEvent("workspaces", nlohmann::json::array({workspace}));
  TEST_CHECK(workspaceChanges == 2);
  state.handleEvent("overview", {{"open", true}, {"mode", "switcher"}});
  TEST_CHECK(!state.isOverviewOpen());
  state.handleEvent("overview", {{"open", true}, {"mode", "workspaces"}});
  TEST_CHECK(state.isOverviewOpen());
  state.reset();
  TEST_CHECK(workspaceChanges == 3 && !state.isOverviewOpen());
}
