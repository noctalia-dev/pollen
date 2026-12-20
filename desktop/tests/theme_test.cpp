#include "core/application_identity.h"
#include "test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/generator/palette_generator.h"
#include "theme/generator/palette_transform.h"
#include "theme/generator/template/template_engine.h"
#include "theme/scheme.h"

#include <cstdint>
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
      TEST_CHECK(out.contains("pollen-theme."));
    }
  }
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
  TEST_CHECK(!generated->dark.empty());
  TEST_CHECK(!generated->light.empty());
  applyPureBlackDark(*generated);
  TEST_CHECK(generated->dark.at("surface") == 0xFF000000U);
}

static void testNoctaliaTemplateSyntax() {
  const auto* builtin = findBuiltinPalette("Pollen");
  TEST_CHECK(builtin != nullptr);
  TEST_CHECK(findBuiltinPalette("Noctalia") == nullptr);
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
  testMaterialPaletteGeneration();
  testNoctaliaTemplateSyntax();
  return 0;
}
