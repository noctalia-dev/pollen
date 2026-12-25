#include "shell/desktop/icons/desktop_folder.h"
#include "shell/desktop/icons/desktop_icon_layout.h"
#include "test_check.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {
  namespace fs = std::filesystem;
  using Cell = DesktopIconCell;
  using Selection = DesktopIconLayout::Selection;

  void groupMoves(const fs::path& state) {
    std::vector<DesktopFile> files{
        {.path = "/Desk/one"}, {.path = "/Desk/two %+"}, {.path = "/Desk/three"}, {.path = "/Desk/four"}
    };
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid grid("DP-1");
    layout.setOutputs({"DP-1"}, "");
    layout.arrange(grid, files, 5, 3);
    TEST_CHECK(grid.slots().at({1, 0}) == 3);
    TEST_CHECK(!fs::exists(state));

    const Selection pair{{0, 0}, {0, 1}};
    // The top destination is blocked. The closest available pair is one row lower.
    const auto offset = grid.snap(&grid, pair, 0, 120, 10, 120, 80);
    TEST_CHECK(offset == Cell{1, 1});
    TEST_CHECK(!layout.move(files, grid, grid, pair, {1, 0}));
    TEST_CHECK(layout.move(files, grid, grid, pair, *offset));
    TEST_CHECK(grid.slots().at({1, 0}) == 3);
    TEST_CHECK(grid.slots().at({0, 2}) == 2);
    TEST_CHECK(grid.slots().at({1, 1}) == 0);
    TEST_CHECK(grid.slots().at({1, 2}) == 1);
    TEST_CHECK(!grid.slots().contains({0, 0}));
    TEST_CHECK((fs::status(state).permissions() & fs::perms::others_read) == fs::perms::none);

    // A group can slide over its own cells without swapping files.
    const Selection row{{1, 0}, {1, 1}, {1, 2}};
    TEST_CHECK(grid.snap(&grid, row, 0, 900, 600, 120, 80) == Cell{3, 0});
    TEST_CHECK(layout.move(files, grid, grid, {{1, 1}, {1, 2}}, {2, -1}));
    const Selection column{{3, 0}, {3, 1}};
    TEST_CHECK(grid.snap(&grid, column, 0, 0, 80, 120, 80) == Cell{0, 1});
    TEST_CHECK(layout.move(files, grid, grid, column, {0, 1}));

    std::ranges::reverse(files);
    files.insert(files.begin(), DesktopFile{.path = "/Desk/added"});
    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1"}, "");
    restored.arrange(grid, files, 2, 3);
    TEST_CHECK(grid.slots().size() == files.size());
    TEST_CHECK(grid.slots().at({1, 0}) == 1);
    restored.arrange(grid, files, 5, 3);
    TEST_CHECK(grid.slots().at({3, 1}) == 4);
    TEST_CHECK(grid.slots().at({3, 2}) == 3);
    TEST_CHECK(grid.slots().at({0, 0}) == 0);
  }

  void navigation(const fs::path& state) {
    const std::vector<DesktopFile> files{{.path = "a"}, {.path = "b"}, {.path = "c"}, {.path = "d"}};
    std::ofstream(state) << R"({"a":[0,0],"b":[0,2],"c":[1,1],"d":[0,0,"DP-2"]})";
    DesktopIconLayout layout(state);
    layout.setOutputs({"DP-1", "DP-2"}, "DP-1");
    DesktopIconLayout::Grid grid("DP-1");
    layout.arrange(grid, files, 2, 3);
    int column = 0;
    Selection selected;
    const auto navigate = [&](KeybindAction action, bool rtl = false) { grid.navigate(action, selected, column, rtl); };
    navigate(KeybindAction::Down);
    TEST_CHECK(selected == Selection{{0, 0}});
    navigate(KeybindAction::Down);
    TEST_CHECK(selected == Selection{{0, 2}});
    navigate(KeybindAction::Right);
    TEST_CHECK(selected == Selection{{1, 1}});
    navigate(KeybindAction::Right);
    TEST_CHECK(selected == Selection{{1, 1}});
    navigate(KeybindAction::Right, true);
    TEST_CHECK(selected == Selection{{0, 0}});
    navigate(KeybindAction::TabPrevious);
    TEST_CHECK(selected == Selection{{1, 1}});
    navigate(KeybindAction::TabNext);
    TEST_CHECK(selected == Selection{{0, 0}});
    navigate(KeybindAction::SelectAll);
    TEST_CHECK(selected == Selection{{0, 0}, {0, 2}, {1, 1}});
    navigate(KeybindAction::Cancel);
    TEST_CHECK(selected.empty());

    layout.arrange(grid, files, 1, 2);
    navigate(KeybindAction::TabNext);
    navigate(KeybindAction::Right);
    TEST_CHECK(column == 1 && selected == Selection{{1, 1}});
    navigate(KeybindAction::Left);
    TEST_CHECK(column == 0 && selected == Selection{{0, 1}});
    navigate(KeybindAction::SelectAll);
    TEST_CHECK(selected.size() == 3);
  }

  void displays(const fs::path& state) {
    std::vector<DesktopFile> files{{.path = "a"}, {.path = "b"}, {.path = "c"}, {.path = "d"}};
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid left("DP-1");
    DesktopIconLayout::Grid right("DP-2");
    const auto both = [&](DesktopIconLayout& model) {
      model.arrange(left, files, 3, 3);
      model.arrange(right, files, 2, 2);
      TEST_CHECK(left.slots().size() + right.slots().size() == files.size());
    };
    layout.setOutputs({"DP-1", "DP-2"}, "DP-1");
    both(layout);
    TEST_CHECK(right.slots().empty());
    TEST_CHECK(!right.snap(&left, {{0, 0}, {0, 1}, {0, 2}}, 0, 0, 0, 120, 80));
    TEST_CHECK(!layout.move(files, left, right, {{0, 0}, {0, 1}, {0, 2}}, {}));
    TEST_CHECK(left.slots().size() == files.size());
    // An identical row and column on another display is a real move.
    const Selection pair{{0, 0}, {0, 1}};
    TEST_CHECK(right.snap(&left, pair, 0, 0, 0, 120, 80) == Cell{});
    TEST_CHECK(layout.move(files, left, right, pair, {}));
    TEST_CHECK(right.slots().at({0, 1}) == 1);
    TEST_CHECK(!layout.move(files, left, right, {{1, 0}}, {-1, 0}));
    TEST_CHECK(right.snap(&left, {{1, 0}}, 0, -120, 0, 120, 80) == Cell{});
    TEST_CHECK(layout.move(files, left, right, {{1, 0}}, {}));
    TEST_CHECK(layout.move(files, left, left, {{0, 2}}, {0, -2}));

    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-2", "DP-1"}, "DP-1");
    both(restored);
    TEST_CHECK(left.slots().at({0, 0}) == 2);
    TEST_CHECK(right.slots().at({0, 0}) == 0);
    TEST_CHECK(right.slots().at({1, 0}) == 3);

    restored.setOutputs({"DP-1"}, "DP-1");
    restored.arrange(left, files, 3, 3);
    TEST_CHECK(left.slots().size() == files.size());
    TEST_CHECK(left.slots().at({0, 0}) == 2);
    TEST_CHECK(restored.move(files, left, left, {{0, 0}}, {2, 1}));
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    both(restored);
    TEST_CHECK(right.slots().at({0, 0}) == 0);
    TEST_CHECK(right.slots().at({0, 1}) == 1);
    TEST_CHECK(left.slots().at({2, 1}) == 2);

    files.push_back({.path = "new"});
    restored.setOutputs({"DP-1", "DP-2"}, "DP-2");
    both(restored);
    TEST_CHECK(left.slots().empty());
    TEST_CHECK(right.slots().at({0, 0}) == 0);
    TEST_CHECK(right.slots().size() == files.size());
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    both(restored);
    TEST_CHECK(left.slots().at({2, 1}) == 2);
    TEST_CHECK(left.slots().at({0, 0}) == 4);
    TEST_CHECK(right.slots().size() == 3);

    restored.renamed(files[0].path, "renamed", {0, 0});
    files[0].path = "renamed";
    DesktopIconLayout renamed(state);
    renamed.setOutputs({"DP-1", "DP-2"}, "DP-1");
    both(renamed);
    TEST_CHECK(right.slots().at({0, 0}) == 0);
    TEST_CHECK(left.slots().at({0, 0}) == 4);
  }

  void arrangeByName(const fs::path& state) {
    const std::vector<DesktopFile> files{
        {.path = "folder", .directory = true}, {.path = "a"}, {.path = "b"}, {.path = "c"}, {.path = "d"}
    };
    std::ofstream(state) << R"({"folder":[1,1],"a":[1,0,"DP-2"],"b":[0,1,"DP-1"],"c":[0,0],"d":[1,0]})";
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid left("DP-1"), right("DP-2");
    layout.setOutputs({"DP-1", "DP-2"}, "DP-1");
    layout.arrange(left, files, 1, 2);
    TEST_CHECK(left.maxScroll() == 1);
    layout.arrangeByName(left, files);
    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    restored.arrange(left, files, 1, 2);
    restored.arrange(right, files, 2, 2);
    TEST_CHECK(left.slots().at({0, 0}) == 0);
    TEST_CHECK(left.slots().at({0, 1}) == 2);
    TEST_CHECK(left.slots().at({1, 0}) == 3);
    TEST_CHECK(left.slots().at({1, 1}) == 4);
    TEST_CHECK(right.slots().at({1, 0}) == 1);

    // Include borrowed icons in the sort without changing their saved display or cell.
    restored.setOutputs({"DP-1"}, "DP-1");
    restored.arrange(left, files, 3, 2);
    restored.arrangeByName(left, files);
    restored.arrange(left, files, 3, 2);
    TEST_CHECK(left.slots().at({0, 1}) == 1);
    TEST_CHECK(left.slots().at({1, 0}) == 2);
    TEST_CHECK(left.slots().at({2, 0}) == 4);
    restored.setOutputs({"DP-1", "DP-2"}, "DP-2");
    restored.arrange(left, files, 3, 2);
    restored.arrange(right, files, 3, 2);
    TEST_CHECK(left.slots().size() == 1 && left.slots().at({1, 0}) == 2);
    TEST_CHECK(right.slots().at({1, 0}) == 1);
    TEST_CHECK(right.slots().size() == 4);
  }

  void lockedPositions(const fs::path& state) {
    std::vector<DesktopFile> files{{.path = "b"}, {.path = "c"}};
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid grid("DP-1");
    layout.setOutputs({"DP-1"}, "");
    layout.arrange(grid, files, 3, 2, {}, true);
    files.insert(files.begin(), DesktopFile{.path = "a"});
    layout.arrange(grid, files, 3, 2, {}, true);
    TEST_CHECK(grid.slots().at({0, 0}) == 1);
    TEST_CHECK(grid.slots().at({0, 1}) == 2);
    TEST_CHECK(grid.slots().at({1, 0}) == 0);

    // Resizing icons may temporarily displace a row. Keep its saved position across restarts.
    layout.arrange(grid, files, 3, 1, {}, true);
    TEST_CHECK(grid.slots().size() == files.size());
    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1"}, "");
    restored.arrange(grid, files, 3, 2, {}, true);
    TEST_CHECK(grid.slots().at({0, 1}) == 2);
    TEST_CHECK(grid.slots().at({1, 0}) == 0);

    // A filename that returns after another file took its cell must not evict that file.
    files[0].path = "aa";
    restored.arrange(grid, files, 3, 2, {}, true);
    files.insert(files.begin(), DesktopFile{.path = "a"});
    restored.arrange(grid, files, 3, 2, {}, true);
    TEST_CHECK(grid.slots().at({1, 0}) == 1);
    TEST_CHECK(grid.slots().at({1, 1}) == 0);
  }

  void createdItems(const fs::path& state) {
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid left("DP-1"), right("DP-2");
    layout.setOutputs({"DP-1", "DP-2"}, "DP-1");
    const DesktopIconLayout::Viewport view{12, 40, 400, 100, 80, 0, false};
    std::vector<DesktopFile> files{{.path = "first"}};
    layout.created(std::vector<fs::path>{"first"}, "DP-2", 267, 155);
    layout.arrange(left, files, 4, 3, view);
    TEST_CHECK(left.slots().empty());
    layout.arrange(right, files, 4, 3, view);
    TEST_CHECK(right.slots().at({2, 1}) == 0);
    files.push_back({.path = "second"});
    files.push_back({.path = "third"});
    layout.created(std::vector<fs::path>{"second", "third"}, "DP-2", 262, 160);
    layout.arrange(right, files, 4, 3, view);
    TEST_CHECK(right.slots().at({2, 1}) == 0);
    TEST_CHECK(right.slots().contains({2, 0}) && right.slots().contains({2, 2}));
    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    restored.arrange(right, files, 4, 3, view);
    TEST_CHECK(right.slots().size() == 3 && right.slots().at({2, 1}) == 0);
  }

  void firstFreeCell(const fs::path& state) {
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid grid("DP-1");
    layout.setOutputs({"DP-1"}, "");
    std::vector<DesktopFile> files{{.path = "/Desk/B.desktop"}, {.path = "/Desk/C.desktop"}};
    const auto rescan = [&] {
      layout.reconcileFiles(files);
      layout.arrange(grid, files, 4, 3);
    };
    rescan();
    files.insert(files.begin(), DesktopFile{.path = "/Desk/A.desktop"});
    rescan();
    TEST_CHECK(grid.slots().at({0, 0}) == 1 && grid.slots().at({0, 1}) == 2);
    TEST_CHECK(grid.slots().at({0, 2}) == 0);

    TEST_CHECK(layout.move(files, grid, grid, {{0, 1}}, {3, 0}));
    files.pop_back();
    rescan();
    files.push_back({.path = "/Desk/C.desktop"});
    rescan();
    TEST_CHECK(grid.slots().at({0, 1}) == 2);
    TEST_CHECK(!grid.slots().contains({3, 1}));
    TEST_CHECK(layout.combine(files, grid, {{0, 0}}, grid, {0, 2}, "Tools"));
    rescan();
    files.push_back({.path = "/Desk/D.desktop"});
    rescan();
    TEST_CHECK(grid.slots().at({0, 0}) == 3 && grid.slots().at({0, 2}) == 0);
    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1"}, "");
    restored.reconcileFiles(files);
    restored.arrange(grid, files, 4, 3);
    TEST_CHECK(grid.slots().at({0, 0}) == 3 && grid.slots().at({0, 1}) == 2);
  }

  void virtualGroups(const fs::path& state) {
    std::vector<DesktopFile> files{
        {.path = "/Desk/a", .inode = 1},
        {.path = "/Desk/b %+", .inode = 2},
        {.path = "/Desk/c", .inode = 3},
        {.path = "/Desk/d", .inode = 4}
    };
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid left("DP-1"), right("DP-2");
    layout.setOutputs({"DP-1", "DP-2"}, "DP-1");
    layout.arrange(left, files, 4, 4);
    layout.arrange(right, files, 4, 4);
    TEST_CHECK(!layout.combine(files, left, {{0, 0}}, left, {0, 0}, "Self"));
    TEST_CHECK(layout.combine(files, left, {{0, 0}}, left, {0, 1}, "New Group"));
    layout.arrange(left, files, 4, 4);
    TEST_CHECK(left.slots().size() == 3 && left.slots().at({0, 1}) == 1);
    TEST_CHECK(!layout.combine(files, left, {{0, 1}}, left, {0, 2}, "Nested"));
    TEST_CHECK(layout.move(files, left, right, {{0, 1}}, {2, 0}));
    TEST_CHECK(layout.combine(files, left, {{0, 2}, {0, 3}}, right, {2, 1}, "Ignored"));
    const auto* group = layout.group(files[1].path);
    TEST_CHECK(group && group->members.size() == 4);
    TEST_CHECK(!layout.renameGroup(*group, ""));
    TEST_CHECK(layout.renameGroup(*group, "Art / Games"));
    auto copy = *group;
    TEST_CHECK(layout.reorder(copy, 2, 0));
    TEST_CHECK(copy.members == std::vector<fs::path>{"/Desk/c", "/Desk/b %+", "/Desk/a", "/Desk/d"});

    DesktopIconLayout restored(state);
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    restored.reconcileFiles(files);
    restored.arrange(left, files, 4, 4);
    restored.arrange(right, files, 4, 4);
    TEST_CHECK(left.slots().empty() && right.slots().at({2, 1}) == 2);
    TEST_CHECK(restored.group("/Desk/c") && *restored.group("/Desk/c") == copy);
    TEST_CHECK(copy.name == "Art / Games");
    restored.setOutputs({"DP-1"}, "DP-1");
    restored.arrange(left, files, 4, 4);
    TEST_CHECK(left.slots().size() == 1);
    restored.setOutputs({"DP-1", "DP-2"}, "DP-1");
    restored.arrange(right, files, 4, 4);
    TEST_CHECK(right.slots().at({2, 1}) == 2);

    files[2].path = "/Desk/external";
    restored.reconcileFiles(files);
    TEST_CHECK(restored.group("/Desk/external"));
    TEST_CHECK(!restored.ungroup(copy));
    restored.renamed(files[0].path, "/Desk/internal", {2, 1});
    files[0].path = "/Desk/internal";
    restored.reconcileFiles(files);
    TEST_CHECK(restored.group("/Desk/external")->members[2] == files[0].path);
    TEST_CHECK(restored.removeMember(*restored.group("/Desk/external"), 0));
    restored.arrange(right, files, 4, 4);
    TEST_CHECK(right.slots().at({2, 1}) == 1);
    files.erase(files.begin() + 1);
    restored.reconcileFiles(files);
    TEST_CHECK(restored.group("/Desk/internal")->members.size() == 2);
    files.pop_back();
    restored.reconcileFiles(files);
    TEST_CHECK(!restored.group("/Desk/internal"));
    restored.arrange(right, files, 4, 4);
    TEST_CHECK(right.slots().at({2, 1}) == 0);
  }

  void invalidGroups(const fs::path& state) {
    std::ofstream(state) << R"({"groups":[{}, {"name":"Broken","members":["/Desk/a",1,"/Desk/a"]},
        {"name":"Valid","members":["/Desk/a","/Desk/b"]},{"name":"Overlap","members":["/Desk/b","/Desk/c"]}]})";
    DesktopIconLayout layout(state);
    TEST_CHECK(layout.group("/Desk/a") && layout.group("/Desk/a")->name == "Valid");
    TEST_CHECK(!layout.group("/Desk/b"));
    TEST_CHECK(layout.ungroup(*layout.group("/Desk/a")));
    TEST_CHECK(!DesktopIconLayout(state).group("/Desk/a"));
  }

  void overflow(const fs::path& state) {
    const std::vector<DesktopFile> files{{.path = "a"}, {.path = "b"}, {.path = "c"}, {.path = "d"}, {.path = "e"}};
    std::ofstream(state) << R"({"a":[1,0],"b":[1,0],"c":[-1,0],"d":[1234567890123,1],"e":"bad"})";
    DesktopIconLayout layout(state);
    DesktopIconLayout::Grid grid("DP-1");
    layout.setOutputs({"DP-1"}, "");
    layout.arrange(grid, files, 2, 2);
    TEST_CHECK(grid.maxScroll() == 1);
    TEST_CHECK(grid.slots().size() == files.size());
    TEST_CHECK(grid.slots().at({1, 0}) == 0);
    // A full viewport must not snap onto an invisible column.
    TEST_CHECK(grid.snap(&grid, {{1, 0}}, 0, 100, 100, 100, 100) == Cell{});
    TEST_CHECK(grid.snap(&grid, {{1, 0}}, 1, 100, 100, 100, 100) == Cell{1, 1});
    std::ofstream(state) << "{";
    DesktopIconLayout reset(state);
    reset.setOutputs({"DP-1"}, "");
    reset.arrange(grid, files, 2, 2);
    TEST_CHECK(grid.slots().at({0, 0}) == 0);
  }
} // namespace

int main() {
  auto pattern = (fs::temp_directory_path() / "pollen-desktop-icons-XXXXXX").string();
  TEST_CHECK(::mkdtemp(pattern.data()));
  const fs::path dir = pattern;
  groupMoves(dir / "layout.json");
  navigation(dir / "navigation.json");
  displays(dir / "displays.json");
  arrangeByName(dir / "by-name.json");
  lockedPositions(dir / "locked.json");
  createdItems(dir / "created.json");
  firstFreeCell(dir / "first-free.json");
  virtualGroups(dir / "groups.json");
  invalidGroups(dir / "invalid-groups.json");
  overflow(dir / "overflow.json");
  fs::remove_all(dir);
}
