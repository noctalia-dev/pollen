#include "render/core/color.h"
#include "tests/test_check.h"
#include "ui/palette_file.h"

#include <print>
#include <string_view>

namespace {
  using luciole::ColorScheme;
  using luciole::defaultPalette;
  using luciole::paletteFile;

  constexpr std::string_view kBothSchemes = "[colors]\nsurface = \"#101010\"\n"
                                            "[dark]\nsurface = \"#202020\"\n"
                                            "[light]\nsurface = \"#e0e0e0\"\n";
  constexpr std::string_view kColorsOnly = "[colors]\nsurface = \"#101010\"\n";

  void testSchemeTables() {
    for (const auto& [scheme, surface] :
         {std::pair{ColorScheme::Auto, "#101010"}, {ColorScheme::Dark, "#202020"}, {ColorScheme::Light, "#e0e0e0"}}) {
      const auto palette = paletteFile(scheme).parse(kBothSchemes, "test");
      TEST_CHECK(palette && palette->surface == hex(surface));
      TEST_CHECK(palette->primary == defaultPalette(scheme).primary);
    }
  }

  void testColorsOnlyFile() {
    const auto automatic = paletteFile(ColorScheme::Auto).parse(kColorsOnly, "test");
    TEST_CHECK(automatic && automatic->surface == hex("#101010"));
    const auto dark = paletteFile(ColorScheme::Dark).parse(kColorsOnly, "test");
    TEST_CHECK(dark && *dark == defaultPalette(ColorScheme::Dark));
    const auto light = paletteFile(ColorScheme::Light).parse(kColorsOnly, "test");
    TEST_CHECK(light && *light == defaultPalette(ColorScheme::Light));
    TEST_CHECK(defaultPalette(ColorScheme::Light) != defaultPalette(ColorScheme::Dark));
  }

  void testErrors() {
    TEST_CHECK(!paletteFile(ColorScheme::Auto).parse("[dark]\nsurface = \"#000000\"\n", "test"));
    TEST_CHECK(!paletteFile(ColorScheme::Light).parse("[light]\nsurface = \"blue\"\n", "test"));
  }
} // namespace

int main() {
  testSchemeTables();
  testColorsOnlyFile();
  testErrors();
  std::println("palette file checks passed");
  return 0;
}
