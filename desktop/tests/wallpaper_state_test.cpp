#include "config/wallpaper_state.h"
#include "test_check.h"

#include <string>
#include <vector>

namespace {

  void testPathsAndPersistence() {
    pollen::desktop::config::WallpaperState state;
    toml::table table;

    // Global wallpaper change writes default, last, and every connector.
    const std::vector<std::string> all{"DP-1", "eDP-1"};
    TEST_CHECK(state.writePathToTable(table, std::nullopt, "/wall/a.png", all));
    state.applyPath(std::nullopt, "/wall/a.png", all);

    TEST_CHECK(state.hasConfigured());
    TEST_CHECK(state.pathFor("DP-1") == "/wall/a.png");
    TEST_CHECK(state.pathFor("eDP-1") == "/wall/a.png");
    TEST_CHECK(state.defaultPath() == "/wall/a.png");
    TEST_CHECK(state.palettePath() == "/wall/a.png");

    // Re-writing the same global path is a no-op.
    TEST_CHECK(!state.writePathToTable(table, std::nullopt, "/wall/a.png", all));

    // Per-connector override updates only that monitor and last (palettePath).
    TEST_CHECK(state.writePathToTable(table, std::string("DP-1"), "/wall/b.png", all));
    state.applyPath(std::string("DP-1"), "/wall/b.png", all);
    TEST_CHECK(state.pathFor("DP-1") == "/wall/b.png");
    TEST_CHECK(state.pathFor("eDP-1") == "/wall/a.png");
    TEST_CHECK(state.defaultPath() == "/wall/a.png");
    TEST_CHECK(state.palettePath() == "/wall/b.png");

    // Reloading into a fresh WallpaperState preserves every path.
    pollen::desktop::config::WallpaperState reloaded;
    reloaded.loadFromTable(table);
    TEST_CHECK(reloaded.pathFor("DP-1") == "/wall/b.png");
    TEST_CHECK(reloaded.pathFor("eDP-1") == "/wall/a.png");
    TEST_CHECK(reloaded.defaultPath() == "/wall/a.png");
    TEST_CHECK(reloaded.palettePath() == "/wall/b.png");

    // Reloading after a monitor override is removed must restore the default.
    table["wallpaper"]["monitors"].as_table()->erase("DP-1");
    reloaded.loadFromTable(table);
    TEST_CHECK(reloaded.pathFor("DP-1") == "/wall/a.png");
    TEST_CHECK(reloaded.palettePath() == "/wall/b.png");
  }

} // namespace

int main() {
  testPathsAndPersistence();
  return 0;
}
