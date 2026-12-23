#include "core/application_identity.h"
#include "test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/community_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/fixed_palette_json.h"
#include "theme/generator/palette_generator.h"
#include "theme/generator/palette_transform.h"
#include "theme/generator/template/template_engine.h"
#include "theme/json_output.h"
#include "theme/scheme.h"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace pollen::desktop::theme;

static void testBuiltinTemplatesMinimalAndHookFree() {
  std::string err;
  const auto templates = loadBuiltinTemplateInfo(&err);
  TEST_CHECK(err.empty());
  TEST_CHECK(templates.size() == 6);
  for (const auto& t : templates) {
    TEST_CHECK(!t.outputDynamic);
    TEST_CHECK(!t.outputPaths.empty());
    for (const auto& out : t.outputPaths) {
      if (t.id == "luciole") {
        TEST_CHECK(out == "$XDG_CONFIG_HOME/luciole/colors.toml");
      } else {
        TEST_CHECK(out.contains("pollen-theme."));
      }
    }
  }
}

static void checkPaletteRoles(const GeneratedPalette& colors) {
  for (const auto* mode : {&colors.dark, &colors.light}) {
    TEST_CHECK(!mode->contains("hover") && !mode->contains("on_hover"));
    for (const auto& role : kColorRoleTokens) {
      TEST_CHECK(mode->contains(std::string(role.token)));
    }
  }
}

static void testPaletteFormat() {
  TEST_CHECK(checkPaletteVersion({{"version", 2}}) && checkPaletteVersion({{"version", 3}}));
  TEST_CHECK(!checkPaletteVersion(nlohmann::json::object()) && !checkPaletteVersion({{"version", "3"}}));
  TEST_CHECK(!checkPaletteVersion({{"version", 1}}) && !checkPaletteVersion({{"version", 4}}));
  for (const auto& builtin : builtinPalettes()) {
    checkPaletteRoles(expandBuiltinPalette(builtin));
  }
  const auto colors = expandBuiltinPalette(builtinPalettes().front());
  auto doc = nlohmann::json::parse(toJson(colors, Scheme::Content, Variant::Both));
  TEST_CHECK(parseGeneratedPalette(doc));
  doc["dark"]["primary"] = "#12zzzz";
  TEST_CHECK(!parseGeneratedPalette(doc));
  doc["dark"].erase("primary");
  TEST_CHECK(!parseGeneratedPalette(doc));
}

static void testCommunityCatalog() {
  const auto palettes = parseCommunityCatalog(R"([
    {"name": "Zed", "dark": {"surface": "#000000", "primary": "#ffffff", "error": 3}},
    {"name": "Ayu Blue", "base": "Ayu", "light": {"primary": "#55b4d4"}},
    {"name": 4}, {"base": "Nameless"}, "Text"
  ])");
  TEST_CHECK(palettes.size() == 2 && palettes[0].name == "Ayu Blue" && palettes[0].family == "Ayu");
  TEST_CHECK(palettes[0].dark.accents.empty() && palettes[0].light.accents == std::vector<std::string>{"#55b4d4"});
  TEST_CHECK(palettes[1].dark.surface == "#000000" && palettes[1].dark.accents.size() == 1);
  TEST_CHECK(parseCommunityCatalog("<html>").empty() && parseCommunityCatalog("{}").empty());
  // A name from the configuration cannot leave the palette directory.
  TEST_CHECK(communityPalettePath("../../x").parent_path() == communityPalettePath("Ayu Blue").parent_path());
  TEST_CHECK(customPalettePath("mine") == customPaletteDir() / "mine.json");
  TEST_CHECK(customPalettePath("/tmp/mine.json") == "/tmp/mine.json");
}

static void testMaterialPaletteGeneration() {
  std::vector<std::uint8_t> rgb(112U * 112U * 3U, 0U);
  for (std::size_t i = 0; i < rgb.size(); i += 3U) {
    rgb[i] = 253U;
    rgb[i + 1U] = 153U;
    rgb[i + 2U] = 0U;
  }
  const auto scheme = schemeFromString("m3-content");
  TEST_CHECK(scheme.has_value());
  auto generated = generate(rgb, *scheme);
  TEST_CHECK(generated.has_value());
  checkPaletteRoles(*generated);
  const auto custom = schemeFromString("vibrant");
  TEST_CHECK(custom);
  const auto vibrant = generate(rgb, *custom);
  TEST_CHECK(vibrant);
  checkPaletteRoles(*vibrant);
  applyPureBlackDark(*generated);
  TEST_CHECK(generated->dark.at("surface") == 0xFF000000U);
}

static void testTemplateSyntax() {
  const auto* builtin = findBuiltinPalette("Pollen");
  TEST_CHECK(builtin != nullptr);
  const auto generatedPalette = expandBuiltinPalette(*builtin);
  TEST_CHECK(generatedPalette.dark.at("primary") == 0xFFFD9900U);

  TemplateEngine::Options opts;
  opts.defaultMode = "dark";
  opts.configTable = std::make_shared<const toml::table>();
  TemplateEngine engine(TemplateEngine::makeThemeData(generatedPalette), opts);

  const auto rendered = engine.render("primary={{colors.primary.default.hex}}");
  TEST_CHECK(rendered.errorCount == 0);
  TEST_CHECK(rendered.text.starts_with("primary=#"));
  TEST_CHECK(rendered.text.size() == 15);
}

int main() {
  setApplicationIdentity({.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP"});
  testBuiltinTemplatesMinimalAndHookFree();
  testPaletteFormat();
  testCommunityCatalog();
  testMaterialPaletteGeneration();
  testTemplateSyntax();
  return 0;
}
