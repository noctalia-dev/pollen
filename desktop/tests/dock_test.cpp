#include "shell/bar/widgets/dock/model.h"
#include "test_check.h"

#include <algorithm>
#include <array>

namespace {
  using namespace shell::dock;
  using namespace pollen::desktop::ipc::dock;

  int outputs[2];
  auto* const left = reinterpret_cast<wl_output*>(&outputs[0]);
  auto* const right = reinterpret_cast<wl_output*>(&outputs[1]);
  const std::array entries{
      DesktopEntry{.id = "org.editor", .name = "Editor", .startupWmClass = "Edit"},
      DesktopEntry{.id = "term", .name = "Terminal"}
  };

  umbriel::Window window(std::string id, std::string app = "Edit", std::string workspace = "a", int x = 0) {
    umbriel::Window w;
    w.windowId = std::move(id);
    w.appId = std::move(app);
    w.workspaceId = std::move(workspace);
    w.title = "Untitled";
    w.x = x;
    return w;
  }

  std::vector<OutputSnapshot> monitors() {
    return {
        {left,
         {{.id = "a", .name = "Main", .index = 1, .active = true},
          {.id = "b", .name = "Empty", .index = 2},
          {.id = "c", .name = "Private", .index = 3}},
         {window("2", "org.editor", "a", 40), window("1"), window("3", "term", "c")}},
        {right, {{.id = "a", .name = "Main", .index = 1, .active = true}}, {window("4")}}
    };
  }

  std::vector<std::string> members(const DockModel& model, std::size_t index) {
    std::vector<std::string> ids;
    for (const auto member : model.tiles.at(index).members) {
      ids.push_back(model.windows.at(member).windowId);
    }
    return ids;
  }

  void scopedMembers() {
    DockWidgetOptions options;
    options.pinned = {"", "org.editor", "missing", "org.editor", "", "missing"};
    options.showAllOutputs = true;
    TEST_CHECK(normalizedPins(options.pinned) == std::vector<std::string>{"org.editor", "missing"});
    DockModel model;
    model.project(monitors(), "4", entries, options);
    TEST_CHECK(model.favorites == 2 && model.tiles.size() == 3);
    TEST_CHECK(model.tiles[0].favorite && model.tiles[0].entry && model.tiles[0].active);
    TEST_CHECK(members(model, 0) == std::vector<std::string>{"1", "2", "4"});
    TEST_CHECK(!model.tiles[1].entry && model.title(model.tiles[1]) == "missing");
    TEST_CHECK(!model.target(model.tiles[1], true));
    TEST_CHECK(members(model, 2) == std::vector<std::string>{"3"});
    TEST_CHECK(model.adjacent(1, options, right) == 2);
    TEST_CHECK(!model.adjacent(-1, options, right));

    options.combineByApp = false;
    model.project(monitors(), "2", entries, options);
    TEST_CHECK(model.tiles.size() == 6 && model.tiles[0].active && model.tiles[3].active);
    TEST_CHECK(model.adjacent(-1, options, left) == 2);
    TEST_CHECK(model.adjacent(1, options, left) == 4);
    TEST_CHECK(members(model, 3) == std::vector<std::string>{"2"});
    model.project(monitors(), "1", entries, options);
    TEST_CHECK(!model.adjacent(-1, options, left));

    options.groupByWorkspace = true;
    options.combineByApp = true;
    options.workspaceGroupContent = WorkspaceGroupContent::Count;
    model.project(monitors(), "4", entries, options);
    TEST_CHECK(model.groups.size() == 4 && model.tiles.size() == 5);
    TEST_CHECK(model.groups[0].label == "Main\u00B71" && model.groups[3].label == "Main\u00B72");
    TEST_CHECK(model.groups[0].count == 2 && model.groups[0].first == 2 && model.groups[0].end == 3);
    TEST_CHECK(model.groups[1].first == model.groups[1].end && !model.groups[1].visible);
    TEST_CHECK(model.groups[3].output == right && model.windowOutputs[model.tiles[4].members.front()] == right);
    TEST_CHECK(model.tiles[0].key != model.tiles[2].key && model.tiles[2].key != model.tiles[4].key);
    TEST_CHECK(members(model, 0) == std::vector<std::string>{"1", "2", "4"});
    TEST_CHECK(members(model, 2) == std::vector<std::string>{"1", "2"});
    TEST_CHECK(members(model, 4) == std::vector<std::string>{"4"});
    TEST_CHECK(!model.tiles[2].active && model.tiles[4].active);
    TEST_CHECK(model.adjacent(1, options, left) == 1);
    TEST_CHECK(model.adjacent(-1, options, right) == 2 && !model.adjacent(1, options, right));

    auto moved = monitors();
    moved[0].windows[1].workspaceId = "b";
    const auto beforeMove = model.generation;
    options.workspaceLabel = WorkspaceLabel::Id;
    options.workspaceGroupContent = WorkspaceGroupContent::Dots;
    model.project(moved, "4", entries, options);
    TEST_CHECK(model.generation != beforeMove && model.groups[1].visible && model.groups[3].label == "a\u00B72");
    TEST_CHECK(members(model, 2) == std::vector<std::string>{"2"});
    TEST_CHECK(members(model, 3) == std::vector<std::string>{"1"});
    options.onlyActiveWorkspace = true;
    model.project(moved, "4", entries, options);
    TEST_CHECK(model.groups.size() == 2 && members(model, 0) == std::vector<std::string>{"2", "4"});
    options.showRunning = false;
    options.combineByApp = false;
    options.pinned.emplace_back("term");
    model.project(moved, "4", entries, options);
    TEST_CHECK(model.groups.empty() && model.tiles.size() == 3 && model.tiles[2].members.empty());
    TEST_CHECK(members(model, 0) == std::vector<std::string>{"2", "4"});
    options.onlyActiveWorkspace = false;
    model.project(moved, "4", entries, options);
    TEST_CHECK(model.adjacent(1, options, left) == 2);
    const auto beforeReset = model.generation;
    model.project({}, {}, entries, options);
    TEST_CHECK(model.generation != beforeReset && model.windows.empty() && model.tiles.size() == 3);
    TEST_CHECK(!model.target(model.tiles[0], false) && model.title(model.tiles[0]) == "Editor");
  }

  void liveSelection() {
    DockModel model;
    DockWidgetOptions options;
    options.showAllOutputs = true;
    auto snapshots = monitors();
    model.project(snapshots, "2", entries, options);
    TEST_CHECK(model.target(model.tiles[0], false)->windowId == "2");
    TEST_CHECK(model.target(model.tiles[0], true)->windowId == "4");
    const auto generation = model.generation;
    const auto revision = model.revision;
    snapshots[1].windows[0].title = "Renamed";
    model.project(snapshots, "4", entries, options);
    TEST_CHECK(model.generation == generation && model.revision != revision);
    TEST_CHECK(model.title(model.tiles[0]) == "Renamed" && model.target(model.tiles[0], true)->windowId == "1");
    model.project(snapshots, "3", entries, options);
    TEST_CHECK(model.target(model.tiles[0], true)->windowId == "4");
    TEST_CHECK(model.target(model.tiles[1], true)->windowId == "3");
    for (auto& snapshot : snapshots) {
      for (auto& w : snapshot.windows) {
        w.minimizeState = WindowMinimizeState{.minimized = true, .minimizable = true};
      }
    }
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.tiles[0].allMinimized && model.generation == generation);
    const auto minimized = model.revision;
    snapshots[0].windows[0].minimizeState->minimized = false;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(!model.tiles[0].allMinimized && model.generation == generation && model.revision != minimized);
    snapshots.pop_back();
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.generation != generation && model.target(model.tiles[0], false)->windowId == "2");
    const auto previous = model.generation;
    snapshots[0].windows[0].windowId = "replacement";
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.generation != previous && model.target(model.tiles[0], true)->windowId == "1");
    snapshots[0].windows[2].iconName = "new-icon";
    const auto beforeIcon = model.generation;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.generation != beforeIcon);
    options.pinned = {"term", "org.editor"};
    model.project(snapshots, {}, entries, options);
    const auto beforeDrag = model.generation;
    std::ranges::reverse(options.pinned);
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.generation != beforeDrag && model.tiles[0].appId == "org.editor");
  }

  void workspaceNumbers() {
    DockModel model;
    DockWidgetOptions options;
    options.showAllOutputs = true;
    options.groupByWorkspace = true;
    options.hiddenWorkspaces = {"Empty"};
    options.workspaceLabel = WorkspaceLabel::Number;
    options.workspaceGroupContent = WorkspaceGroupContent::Count;
    auto snapshots = monitors();
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups[1].label == "3·1" && model.groups[2].label == "1·2");
    const auto generation = model.generation;
    const auto revision = model.revision;
    snapshots[0].workspaces.erase(snapshots[0].workspaces.begin() + 1);
    snapshots[0].workspaces[1].index = 2;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups[1].label == "2·1" && model.generation == generation && model.revision != revision);
    options.workspaceLabel = WorkspaceLabel::Id;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups[1].label == "c·1");
    options.workspaceLabel = WorkspaceLabel::None;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups[1].label.empty() && model.groups[1].count == 1);
  }

  void workspaceFilters() {
    DockModel model;
    DockWidgetOptions options;
    options.groupByWorkspace = true;
    options.hiddenWorkspaces = {"Main", "Private"};
    auto snapshots = monitors();
    snapshots.pop_back();
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups.size() == 2 && model.groups[0].count == 2);
    snapshots[0].workspaces[0].active = false;
    snapshots[0].workspaces[1].active = true;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups.size() == 1 && model.groups[0].visible && model.tiles.empty());
    options.hiddenWorkspaces.clear();
    model.project(snapshots, {}, entries, options);
    const auto generation = model.generation;
    snapshots[0].workspaces[1].active = false;
    snapshots[0].workspaces[2].active = true;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(!model.groups[1].visible && model.generation != generation);
    const auto settled = model.generation;
    snapshots[0].workspaces[2].active = false;
    snapshots[0].workspaces[0].active = true;
    snapshots[0].workspaces[0].name = "Renamed";
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.groups[0].label == "Renamed" && model.generation == settled);
    snapshots[0].windows.push_back(window("new", "term", "Renamed"));
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.windows.size() == 3);
    options.groupByWorkspace = false;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.windows.size() == 4);
    options.onlyActiveWorkspace = true;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.windows.size() == 2);
  }

  void identityAndOrder() {
    DockModel model;
    DockWidgetOptions options;
    auto snapshots = monitors();
    snapshots.pop_back();
    auto& windows = snapshots[0].windows;
    windows = {window("alpha", ""),         window("beta", ""),          window("c", "Alpha"), window("d", "alpha"),
               window("e", "other.editor"), window("e", "other.editor"), window("", "term")};
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.windows.size() == 5 && model.tiles.size() == 4);
    TEST_CHECK(members(model, 0) == std::vector<std::string>{"alpha"});
    TEST_CHECK(members(model, 1) == std::vector<std::string>{"beta"});
    TEST_CHECK(model.tiles[0].key != model.tiles[2].key);
    TEST_CHECK(members(model, 2) == std::vector<std::string>{"c", "d"});
    TEST_CHECK(!model.tiles[3].entry);
    windows = {window("y", "term", "a", -2), window("e", "other.editor", "a", -1), window("c", "Alpha")};
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(model.tiles.size() == 3 && members(model, 0).front() == "c" && members(model, 1).front() == "e");
    TEST_CHECK(model.tiles.back().appId == "term");
    options.groupByWorkspace = true;
    options.combineByApp = false;
    windows[0].x = -1;
    windows[0].y = -5;
    model.project(snapshots, {}, entries, options);
    TEST_CHECK(members(model, 0).front() == "y" && members(model, 1).front() == "e");
  }
} // namespace

int main() {
  scopedMembers();
  liveSelection();
  workspaceNumbers();
  workspaceFilters();
  identityAndOrder();
}
