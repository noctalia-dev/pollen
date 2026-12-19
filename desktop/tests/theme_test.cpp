#include "core/application_identity.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/palette_generator.h"
#include "theme/palette_transform.h"
#include "theme/scheme.h"
#include "theme/template_engine.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

using namespace noctalia::theme;

static void testBuiltinTemplatesMinimalAndHookFree() {
  std::string err;
  const auto templates = loadBuiltinTemplateInfo(&err);
  assert(err.empty());
  assert(templates.size() == 6);
  for (const auto& t : templates) {
    assert(!t.outputDynamic);
    assert(!t.outputPaths.empty());
    for (const auto& out : t.outputPaths) {
      assert(out.contains("pollen-theme."));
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
  assert(scheme.has_value());
  auto generated = generate(rgb, *scheme);
  assert(generated.has_value());
  assert(!generated->dark.empty());
  assert(!generated->light.empty());
  applyPureBlackDark(*generated);
  assert(generated->dark.at("surface") == 0xFF000000U);
}

static void testNoctaliaTemplateSyntax() {
  const auto* builtin = findBuiltinPalette("Pollen");
  assert(builtin != nullptr);
  assert(findBuiltinPalette("Noctalia") == nullptr);
  const auto generatedPalette = expandBuiltinPalette(*builtin);
  assert(generatedPalette.dark.at("primary") == 0xFFFD9900U);

  TemplateEngine::Options opts;
  opts.defaultMode = "dark";
  opts.configTable = std::make_shared<const toml::table>();
  TemplateEngine engine(TemplateEngine::makeThemeData(generatedPalette), opts);

  const auto rendered = engine.render("primary={{colors.primary.default.hex}}");
  assert(rendered.errorCount == 0);
  assert(rendered.text.starts_with("primary=#"));
  assert(rendered.text.size() == 15);
}

int main() {
  setApplicationIdentity({.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP"});
  testBuiltinTemplatesMinimalAndHookFree();
  testMaterialPaletteGeneration();
  testNoctaliaTemplateSyntax();
  return 0;
}
