#include "core/application_identity.h"
#include "test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/community_palettes.h"
#include "theme/community_templates.h"
#include "theme/custom_palettes.h"
#include "theme/fixed_palette_json.h"
#include "theme/generator/palette_generator.h"
#include "theme/generator/palette_transform.h"
#include "theme/generator/template/template_config_runner.h"
#include "theme/generator/template/template_engine.h"
#include "theme/gtk_extensions.h"
#include "theme/json_output.h"
#include "theme/scheme.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace pollen::desktop::theme;

void testCommunityCache();

static void testBuiltinTemplates() {
  std::string err;
  const auto templates = loadBuiltinTemplateInfo(&err);
  TEST_CHECK(err.empty());
  TEST_CHECK(templates.size() == 5);
  bool foundQt = false;
  for (const auto& t : templates) {
    if (t.id == "qt") {
      foundQt = true;
      TEST_CHECK(t.outputPaths == std::vector<std::string>{"$XDG_DATA_HOME/color-schemes/pollen-theme.colors"});
    }
    TEST_CHECK(!t.outputDynamic);
    TEST_CHECK(!t.outputPaths.empty());
    for (const auto& out : t.outputPaths) {
      if (t.id == "luciole") {
        TEST_CHECK(out == "$XDG_CONFIG_HOME/luciole/colors.toml");
      } else if (!out.ends_with("/gtk.css")) {
        TEST_CHECK(out.contains("pollen-theme."));
      }
    }
  }
  TEST_CHECK(foundQt);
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
  TEST_CHECK(customPalettePath("/tmp/mine").parent_path() == customPaletteDir());
  TEST_CHECK(customPalettePath("../mine").parent_path() == customPaletteDir());
}

static void testCommunityTemplateCatalog() {
  TEST_CHECK(safeTemplateId("App-1_test"));
  for (const auto* id : {"", ".", "..", "../app", "a/b", "a.b", "a b", "app\n"}) {
    TEST_CHECK(!safeTemplateId(id));
  }
  TEST_CHECK(
      communityFileUrl("my-app", "dir/a b?#") == "https://api.pollendesktop.com/templates/my-app/dir/a%20b%3F%23"
  );
  TEST_CHECK(parseCommunityTemplates("not JSON").empty());
  auto catalog = nlohmann::json::parse(R"([{"name":"my-app","category":"editor","files":[
    {"name":"template.toml","md5":"0123456789abcdef0123456789abcdef","mode":"0664"},
    {"name":"README.md","md5":"0123456789abcdef0123456789abcdef","mode":"0644"},
    {"name":"bin/tool","md5":"0123456789ABCDEF0123456789ABCDEF","mode":"0644"}
  ]}])");
  const auto apps = parseCommunityTemplates(catalog.dump());
  TEST_CHECK(apps.size() == 1 && apps[0].id == "my-app" && apps[0].category == "editor");
  TEST_CHECK(apps[0].files.size() == 3);
  TEST_CHECK(apps[0].files[2].md5 == "0123456789abcdef0123456789abcdef");
  TEST_CHECK(parseCommunityTemplates(communityInventory(apps[0])) == apps);
  auto invalid = catalog;
  for (const auto* name :
       {"", "/file", "./file", "bin/..", "bin//tool", "file/", "bin/\n", "README.md", "README.md/sub"}) {
    invalid[0]["files"][2]["name"] = name;
    TEST_CHECK(parseCommunityTemplates(invalid.dump()).empty());
  }
  invalid = catalog;
  invalid[0]["files"][1]["name"] = "other";
  TEST_CHECK(parseCommunityTemplates(invalid.dump()).empty());
  invalid = catalog;
  invalid[0]["files"][0]["mode"] = "0755";
  TEST_CHECK(parseCommunityTemplates(invalid.dump()).empty());
  invalid = catalog;
  invalid[0]["files"][2]["md5"] = "bad";
  TEST_CHECK(parseCommunityTemplates(invalid.dump()).empty());
  invalid[0]["name"] = "bad";
  catalog.push_back(invalid[0]);
  TEST_CHECK(parseCommunityTemplates(catalog.dump()) == apps);
  catalog.push_back(nlohmann::json(catalog[0]));
  TEST_CHECK(parseCommunityTemplates(catalog.dump()).empty());
}

static void testCommunityTemplateReview() {
  using namespace pollen::desktop::ipc::community;
  const CommunityApp app{
      "my-app", "editor", {{"template.toml", {}}, {"README.md", {}}, {"dark.css", {}}, {"light.css", {}}}
  };
  const std::string head = R"(
    [catalog.my-app]
    name = "Editor"
    category = "editor"
    [templates.main]
  )";
  const std::string base = head + R"(
    input_path_modes = { dark = "dark.css", light = "light.css" }
    output_path = ["~/one", "$XDG_CONFIG_HOME/two"]
    index = 2
  )";
  const auto manifest = base + R"(
    reload = { command = ["editor", "reload"] }
    [templates.extra]
    input_path = "light.css"
    output_path = "~/extra"
    requires_path = "~/installed"
    reload = { process = "editor", signal = "SIGUSR1" }
    [templates.disabled]
    enabled = false
    input_path = "light.css"
    gtk_extension = "gtk4"
  )";
  const auto review = reviewCommunityTemplate(app, manifest);
  TEST_CHECK(review.state == State::Ready && review.name == "Editor");
  TEST_CHECK(review.entries.size() == 2 && !review.reloadApproval.empty());
  const auto& extra = review.entries.front();
  TEST_CHECK(extra.id == "extra" && extra.requiresPath == "~/installed");
  TEST_CHECK(extra.reload.contains("SIGUSR1") && review.entries.back().reload.contains("editor"));
  TEST_CHECK((review.entries.back().outputs == std::vector<std::string>{"~/one", "$XDG_CONFIG_HOME/two"}));
  const auto explicitShell = base + "reload = { command = ['sh', '-c', 'true'] }";
  const auto shellReview = reviewCommunityTemplate(app, explicitShell);
  TEST_CHECK(shellReview.state == State::Ready);
  auto shellRoot = toml::parse(explicitShell);
  TEST_CHECK(prepareCommunityTemplate(shellRoot, app.id, {review.reloadApproval}));
  TEST_CHECK(!shellRoot["templates"]["main"]["reload"]);
  shellRoot = toml::parse(explicitShell);
  TEST_CHECK(prepareCommunityTemplate(shellRoot, app.id, {shellReview.reloadApproval}));
  TEST_CHECK(shellRoot["templates"]["main"]["reload"]);
  auto root = toml::parse(manifest);
  TEST_CHECK(prepareCommunityTemplate(root, app.id, {review.reloadApproval}));
  TEST_CHECK(root["templates"]["main"]["reload"] && root["templates"]["extra"]["reload"]);
  root["templates"]["main"]["reload"].as_table()->insert_or_assign("command", toml::array{"editor", "other"});
  TEST_CHECK(prepareCommunityTemplate(root, app.id, {review.reloadApproval}));
  TEST_CHECK(!root["templates"]["main"]["reload"] && !root["templates"]["extra"]["reload"]);
  TEST_CHECK(root["templates"]["main"]["output_path"]);
  root = toml::parse(manifest);
  TEST_CHECK(prepareCommunityTemplate(root, app.id, {}));
  TEST_CHECK(!root["templates"]["extra"]["reload"]);
  const auto gtk =
      reviewCommunityTemplate(app, base + "\n[templates.other]\ninput_path='dark.css'\ngtk_extension='gtk3'");
  TEST_CHECK(gtk.state == State::Ready && gtk.entries.front().builtinTemplate == "gtk3");
  TEST_CHECK(gtk.entries.front().outputs.front() == "$XDG_CONFIG_HOME/gtk-3.0/pollen-extensions/my-app.other.css");
  for (const auto* invalid : {"gtk_extension='qt'", "gtk_extension='gtk3'\npost_hook='true'"}) {
    TEST_CHECK(reviewCommunityTemplate(app, head + "input_path='dark.css'\n" + invalid).state == State::Failed);
  }
  const auto firefox =
      reviewCommunityTemplate(app, head + "input_path='dark.css'\noutput_path='out'\npost_action='firefox-theme'");
  TEST_CHECK(firefox.state == State::Failed);
  for (const auto* invalid :
       {"enabled=false",
        "enabled=0",
        "pre_hook=1",
        "undo_hook=' '",
        "post_hook='{{ config_dir }}/missing'",
        "post_action='unknown'",
        "unknown=true",
        "hook_async=false",
        "requires_path=[]",
        "pre_hook='true'",
        "post_hook='true'",
        "undo_hook='true'",
        "input_path_dynamic='true'",
        "output_path_dynamic='true'",
        "reload={command='hello'}",
        "reload={process='app',signal='SIGKILL'}",
        "[templates.off]\nenabled=false\npost_hook='true'",
        "[templates.other]\ninput_path='dark.css'",
        "[catalog.other]",
        "[unexpected]",
        "[bad"}) {
    TEST_CHECK(reviewCommunityTemplate(app, base + invalid) == TemplateReview{});
  }
  for (const auto* invalid :
       {"input_path_modes={dark='dark.css'}", "input_path_modes={dark='dark.css',light='missing'}",
        "input_path='../dark.css'", "input_path='missing'"}) {
    TEST_CHECK(reviewCommunityTemplate(app, head + "output_path='out'\n" + invalid).state == State::Failed);
  }
  for (const auto* invalid : {"output_path=[]", "output_path=['ok',1]", "output_path_dynamic=' '"}) {
    TEST_CHECK(reviewCommunityTemplate(app, head + "input_path='dark.css'\n" + invalid).state == State::Failed);
  }
  auto other = app;
  other.id = "other";
  TEST_CHECK(reviewCommunityTemplate(other, base).state == State::Failed);
}

static void testCommunityTemplateExecution() {
  std::string dir = "/tmp/pollen-template-XXXXXX";
  TEST_CHECK(::mkdtemp(dir.data()));
  const std::filesystem::path bundle(dir);
  std::ofstream(bundle / "dark") << "dark-{{colors.primary.default.hex}}";
  std::ofstream(bundle / "light") << "light-{{colors.primary.default.hex}}";
  const CommunityApp app{"fixture", "editor", {{"template.toml", {}}, {"README.md", {}}, {"dark", {}}, {"light", {}}}};
  const std::string marker = dir + "/marker";
  const std::string manifest = R"(
    [catalog.fixture]
    name = 'Fixture'
    category = 'editor'
    [templates.main]
    input_path_modes = {dark='dark', light='light'}
    hook_async = false
    output_path_dynamic = 'printf D >> )"
      + marker
      + "; printf output'\n"
        "pre_hook = 'printf B >> "
      + marker
      + "'\n"
        "post_hook = 'printf A >> "
      + marker
      + "'\n";
  TEST_CHECK(reviewCommunityTemplate(app, manifest).state == pollen::desktop::ipc::community::State::Failed);
  // A local config can still run hooks and dynamic path commands.
  TEST_CHECK(!std::filesystem::exists(marker) && !std::filesystem::exists(bundle / "output"));
  const auto colors = expandBuiltinPalette(*findBuiltinPalette("Pollen"));
  auto run = [&](const std::string& config, const char* mode) {
    TemplateEngine::Options options;
    options.defaultMode = mode;
    options.configTable = std::make_shared<const toml::table>(toml::parse(config));
    TemplateConfigRunner runner(TemplateEngine::makeThemeData(colors), options);
    return runner.processConfigTemplates(*options.configTable, bundle / "template.toml");
  };
  TEST_CHECK(run(manifest + "enabled=false", "dark"));
  TEST_CHECK(run(manifest + "requires_path='missing'", "dark"));
  TEST_CHECK(!std::filesystem::exists(marker) && !std::filesystem::exists(bundle / "output"));
  for (const auto* mode : {"dark", "light"}) {
    TEST_CHECK(run(manifest, mode));
    std::string output;
    std::ifstream(bundle / "output") >> output;
    TEST_CHECK(output.starts_with(std::string(mode) + "-#"));
  }
  TEST_CHECK(!run(
      "[templates.failed]\ninput_path='dark'\noutput_path_dynamic='false'\npost_hook='printf X >> " + marker + "'",
      "dark"
  ));
  std::string hooks;
  std::ifstream(marker) >> hooks;
  TEST_CHECK(hooks == "DBADBA");
  std::filesystem::remove_all(bundle);
}

static void testGtkExtensions() {
  std::string dir = "/tmp/pollen-gtk-XXXXXX";
  TEST_CHECK(::mkdtemp(dir.data()));
  const std::filesystem::path root(dir);
  const char* old = std::getenv("XDG_CONFIG_HOME");
  const std::optional<std::string> saved = old ? std::optional<std::string>(old) : std::nullopt;
  ::setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
  std::ofstream(root / "app.css") << ".app { color: {{colors.primary.default.hex}}; }";
  const auto manifest = toml::parse(R"(
    [catalog.app]
    [templates.one]
    input_path = "app.css"
    gtk_extension = "gtk3"
    [templates.two]
    input_path = "app.css"
    gtk_extension = "gtk4"
  )");
  const auto extension = root / "gtk-3.0/pollen-extensions/app.one.css";
  const auto run = [&](std::unordered_set<std::string> enabled) {
    TemplateEngine::Options options;
    options.gtkExtensions = std::move(enabled);
    options.configTable = std::make_shared<const toml::table>();
    const auto colors = expandBuiltinPalette(*findBuiltinPalette("Pollen"));
    TemplateConfigRunner runner(TemplateEngine::makeThemeData(colors), options);
    TEST_CHECK(runner.processConfigTemplates(manifest, root / "template.toml"));
  };
  const auto index = [&] {
    std::ifstream in(root / "gtk-3.0/pollen-extensions.css");
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  // Nothing renders unless its built-in GTK template is enabled.
  run({});
  TEST_CHECK(!std::filesystem::exists(root / "gtk-3.0") && !std::filesystem::exists(root / "gtk-4.0"));
  run({"gtk3"});
  TEST_CHECK(std::filesystem::exists(extension) && !std::filesystem::exists(root / "gtk-4.0"));
  auto files = gtkExtensionFiles(manifest, "gtk3");
  TEST_CHECK(files == std::vector{extension});
  files.push_back(extension.parent_path() / "missing.css");
  TEST_CHECK(syncGtkExtensions("gtk3", files));
  TEST_CHECK(index().contains("@import url(\"pollen-extensions/app.one.css\");") && !index().contains("missing"));
  TEST_CHECK(syncGtkExtensions("gtk3", {}));
  TEST_CHECK(!index().contains("@import") && !std::filesystem::exists(extension));
  if (saved) {
    ::setenv("XDG_CONFIG_HOME", saved->c_str(), 1);
  } else {
    ::unsetenv("XDG_CONFIG_HOME");
  }
  std::filesystem::remove_all(root);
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
  testBuiltinTemplates();
  testPaletteFormat();
  testCommunityCatalog();
  testCommunityTemplateCatalog();
  testCommunityTemplateReview();
  testCommunityTemplateExecution();
  testCommunityCache();
  testGtkExtensions();
  testMaterialPaletteGeneration();
  testTemplateSyntax();
  return 0;
}
