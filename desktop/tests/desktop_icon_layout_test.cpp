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
    layout.arrange(files, 5, 3);
    TEST_CHECK(layout.slots().at({1, 0}) == 3);
    TEST_CHECK(!fs::exists(state));

    const Selection pair{{0, 0}, {0, 1}};
    // The top destination is blocked. The closest available pair is one row lower.
    const auto offset = layout.snap(pair, 0, 120, 10, 120, 80);
    TEST_CHECK(offset == Cell{1, 1});
    TEST_CHECK(!layout.move(files, pair, {1, 0}));
    TEST_CHECK(layout.move(files, pair, offset));
    TEST_CHECK(layout.slots().at({1, 0}) == 3);
    TEST_CHECK(layout.slots().at({0, 2}) == 2);
    TEST_CHECK(layout.slots().at({1, 1}) == 0);
    TEST_CHECK(layout.slots().at({1, 2}) == 1);
    TEST_CHECK(!layout.slots().contains({0, 0}));
    TEST_CHECK((fs::status(state).permissions() & fs::perms::others_read) == fs::perms::none);

    // A group can slide over its own cells without swapping files.
    const Selection row{{1, 0}, {1, 1}, {1, 2}};
    TEST_CHECK(layout.snap(row, 0, 900, 600, 120, 80) == Cell{3, 0});
    TEST_CHECK(layout.move(files, {{1, 1}, {1, 2}}, {2, -1}));
    const Selection column{{3, 0}, {3, 1}};
    TEST_CHECK(layout.snap(column, 0, 0, 80, 120, 80) == Cell{0, 1});
    TEST_CHECK(layout.move(files, column, {0, 1}));

    std::ranges::reverse(files);
    files.insert(files.begin(), DesktopFile{.path = "/Desk/added"});
    DesktopIconLayout restored(state);
    restored.arrange(files, 2, 3);
    TEST_CHECK(restored.slots().size() == files.size());
    TEST_CHECK(restored.slots().at({1, 0}) == 1);
    restored.arrange(files, 5, 3);
    TEST_CHECK(restored.slots().at({3, 1}) == 4);
    TEST_CHECK(restored.slots().at({3, 2}) == 3);
    TEST_CHECK(restored.slots().at({0, 0}) == 0);
  }

  void overflow(const fs::path& state) {
    const std::vector<DesktopFile> files{{.path = "a"}, {.path = "b"}, {.path = "c"}, {.path = "d"}, {.path = "e"}};
    std::ofstream(state) << R"({"a":[1,0],"b":[1,0],"c":[-1,0],"d":[1234567890123,1],"e":"bad"})";
    DesktopIconLayout layout(state);
    layout.arrange(files, 2, 2);
    TEST_CHECK(layout.maxScroll() == 1);
    TEST_CHECK(layout.slots().size() == files.size());
    TEST_CHECK(layout.slots().at({1, 0}) == 0);
    // A full viewport must not snap onto an invisible column.
    TEST_CHECK(layout.snap({{1, 0}}, 0, 100, 100, 100, 100) == Cell{});
    TEST_CHECK(layout.snap({{1, 0}}, 1, 100, 100, 100, 100) == Cell{1, 1});
    std::ofstream(state) << "{";
    DesktopIconLayout reset(state);
    reset.arrange(files, 2, 2);
    TEST_CHECK(reset.slots().at({0, 0}) == 0);
  }
} // namespace

int main() {
  auto pattern = (fs::temp_directory_path() / "pollen-desktop-icons-XXXXXX").string();
  TEST_CHECK(::mkdtemp(pattern.data()));
  const fs::path dir = pattern;
  groupMoves(dir / "layout.json");
  overflow(dir / "overflow.json");
  fs::remove_all(dir);
}
