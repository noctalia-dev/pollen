#include "config/wallpaper_state.h"
#include "test_check.h"

#include <string>
#include <vector>

namespace {

  void testPathsAndPersistence() {
    noctalia::config::WallpaperState state;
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
    noctalia::config::WallpaperState reloaded;
    reloaded.loadFromTable(table);
    TEST_CHECK(reloaded.pathFor("DP-1") == "/wall/b.png");
    TEST_CHECK(reloaded.pathFor("eDP-1") == "/wall/a.png");
    TEST_CHECK(reloaded.defaultPath() == "/wall/a.png");
    TEST_CHECK(reloaded.palettePath() == "/wall/b.png");
  }

  void testFavoritesAndTheme() {
    noctalia::config::WallpaperState state;
    WallpaperFavorite preset;
    preset.themeMode = ThemeMode::Light;
    preset.paletteSource = PaletteSource::Builtin;
    preset.builtinPalette = "Pollen";

    TEST_CHECK(state.upsertFavorite("/wall/fav.png", preset));
    TEST_CHECK(state.isFavorite("/wall/fav.png"));
    TEST_CHECK(!state.isFavorite("/wall/other.png"));

    ThemeConfig base;
    base.mode = ThemeMode::Dark;
    base.source = PaletteSource::Wallpaper;
    const ThemeConfig resolved = state.themeFor(base, "/wall/fav.png");
    TEST_CHECK(resolved.mode == ThemeMode::Light);
    TEST_CHECK(resolved.source == PaletteSource::Builtin);
    TEST_CHECK(resolved.builtinPalette == "Pollen");

    // Round-trip through TOML.
    toml::table table;
    state.writeFavoritesToTable(table);
    noctalia::config::WallpaperState reloaded;
    reloaded.loadFromTable(table);
    TEST_CHECK(reloaded.favorites().size() == 1);
    const auto* fav = reloaded.favorite("/wall/fav.png");
    TEST_CHECK(fav != nullptr);
    TEST_CHECK(fav->themeMode == ThemeMode::Light);
    TEST_CHECK(fav->paletteSource == PaletteSource::Builtin);
    TEST_CHECK(fav->builtinPalette == "Pollen");

    // Removing a favorite clears it and writes an empty array.
    TEST_CHECK(reloaded.removeFavorite("/wall/fav.png"));
    TEST_CHECK(!reloaded.removeFavorite("/wall/fav.png"));
    TEST_CHECK(reloaded.favorites().empty());
    reloaded.writeFavoritesToTable(table);
    const auto* arr = table["wallpaper"]["favorite"].as_array();
    TEST_CHECK(arr != nullptr && arr->empty());
  }

} // namespace

int main() {
  testPathsAndPersistence();
  testFavoritesAndTheme();
  return 0;
}
