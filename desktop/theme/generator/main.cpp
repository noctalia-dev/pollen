#include "app/shell_identity.h"
#include "cli/completions.h"
#include "cli/parse.h"
#include "cli/schema_theme.h"
#include "core/files/resource_paths.h"
#include "system/process/process.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/community_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/fixed_palette.h"
#include "theme/fixed_palette_json.h"
#include "theme/generator/image_loader.h"
#include "theme/generator/palette_generator.h"
#include "theme/generator/palette_transform.h"
#include "theme/generator/template/template_config_runner.h"
#include "theme/generator/template/template_engine.h"
#include "theme/json_output.h"
#include "theme/scheme.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  using namespace pollen::desktop::theme;
  using nlohmann::json;

  int undoTemplates(
      const std::filesystem::path& path, const std::optional<std::string>& builtinId, const GeneratedPalette& palette,
      TemplateEngine::Options options
  ) {
    toml::table root;
    try {
      root = toml::parse_file(path.string());
    } catch (const toml::parse_error& err) {
      std::println(stderr, "pollen-theme: failed to parse '{}': {}", path.string(), err.what());
      return 1;
    }
    const auto* templates = root["templates"].as_table();
    if (!templates) {
      std::println(stderr, "pollen-theme: missing templates in '{}'", path.string());
      return 1;
    }
    struct Hook {
      std::string_view id;
      std::string_view command;
      std::int64_t index;
    };
    std::vector<Hook> hooks;
    bool found = false;
    for (const auto& [key, node] : *templates) {
      const auto* entry = node.as_table();
      if (builtinId && (entry ? builtinCatalogId(key.str(), *entry) : key.str()) != *builtinId) {
        continue;
      }
      found = true;
      if (!entry || (entry->contains("enabled") && !(*entry)["enabled"].is_boolean())) {
        std::println(stderr, "pollen-theme: invalid template '{}'", key.str());
        return 1;
      }
      if (!(*entry)["enabled"].value_or(true) || !entry->contains("undo_hook")) {
        continue;
      }
      const auto* hook = entry->get_as<std::string>("undo_hook");
      if (!hook) {
        std::println(stderr, "pollen-theme: invalid undo hook for template '{}'", key.str());
        return 1;
      }
      if (!hook->get().empty()) {
        hooks.push_back({key.str(), hook->get(), (*entry)["index"].value_or(std::int64_t{0})});
      }
    }
    if (builtinId && !found) {
      std::println(stderr, "pollen-theme: cannot undo unknown built-in template '{}'", *builtinId);
    }
    if (hooks.empty()) {
      return 0;
    }
    std::ranges::stable_sort(hooks, {}, &Hook::index);
    options.configDir = path.parent_path().string();
    options.configFile = path.string();
    TemplateEngine engine(TemplateEngine::makeThemeData(palette), std::move(options));
    int status = 0;
    for (const auto& hook : hooks) {
      const auto rendered = engine.render(hook.command);
      if (rendered.errorCount != 0 || rendered.text.empty()) {
        std::println(stderr, "pollen-theme: failed to render undo hook for template '{}'", hook.id);
        // A broken built-in hook cannot be fixed by retrying.
        if (!builtinId) {
          status = 1;
        }
        continue;
      }
      const auto result = process::runSync(rendered.text, {.inheritProcessGroup = true});
      if (!result.err.empty()) {
        std::print(stderr, "{}", result.err);
      }
      if (!result) {
        std::println(stderr, "pollen-theme: undo hook for '{}' exited with code {}", hook.id, result.exitCode);
        status = 1;
      }
    }
    return status;
  }

  int listPalettes() {
    json out = json::array();
    for (const auto& palette : builtinPalettes()) {
      out.push_back({{"id", palette.name}, {"name", palette.name}, {"source", "builtin"}});
    }
    for (const auto& palette : availableCustomPalettes()) {
      out.push_back({{"id", palette.name}, {"name", palette.name}, {"source", "custom"}});
    }
    std::println("{}", out.dump(2));
    return 0;
  }

  // Printed like the community catalog, so the desktop reads both the same way.
  int previewSchemes(const std::string& imagePath) {
    json out = json::array();
    std::vector<std::uint8_t> rgb;
    bool material = false;
    for (const auto& [name, scheme] : kSchemeEntries) {
      // Schemes of one family share the resized image.
      if (rgb.empty() || material != isMaterialScheme(scheme)) {
        auto loaded = loadAndResize(imagePath, scheme);
        if (!loaded) {
          std::println(stderr, "pollen-theme: {}", loaded.error());
          return 1;
        }
        rgb = std::move(loaded->rgb);
        material = isMaterialScheme(scheme);
      }
      const auto generated = generate(rgb, scheme);
      if (!generated) {
        std::println(stderr, "pollen-theme: {}", generated.error());
        return 1;
      }
      const auto colors = [](const TokenMap& tokens) {
        json mode = json::object();
        for (const auto* token : {"surface", "primary", "secondary", "tertiary", "error"}) {
          mode[token] = std::format("#{:06x}", tokens.at(token) & 0xFFFFFFU);
        }
        return mode;
      };
      out.push_back({{"name", name}, {"dark", colors(generated->dark)}, {"light", colors(generated->light)}});
    }
    std::println("{}", out.dump(2));
    return 0;
  }

  int listTemplates() {
    std::string err;
    const auto entries = loadBuiltinTemplateInfo(&err);
    if (!err.empty()) {
      std::println(stderr, "pollen-theme: {}", err);
      return 1;
    }
    json out = json::array();
    for (const auto& entry : entries) {
      out.push_back({
          {"id", entry.id},
          {"name", entry.name},
          {"category", entry.category},
          {"outputs", entry.outputPaths},
      });
    }
    std::println("{}", out.dump(2));
    return 0;
  }

  std::optional<std::pair<std::filesystem::path, std::filesystem::path>> parseRenderPair(std::string_view value) {
    const auto sep = value.find(':');
    if (sep == std::string_view::npos || sep == 0 || sep + 1 >= value.size()) {
      return std::nullopt;
    }
    return std::pair<std::filesystem::path, std::filesystem::path>{value.substr(0, sep), value.substr(sep + 1)};
  }

} // namespace

int main(int argc, char* argv[]) {
  namespace cli = pollen::desktop::cli;
  if (argc >= 3 && std::string_view(argv[1]) == "complete" && std::string_view(argv[2]) == "--") {
    return cli::completeWords(cli::kThemeCmd, {argv + 3, argv + argc});
  }
  setApplicationIdentity(shellApplicationIdentity());
  const auto args =
      cli::parseOrReport(cli::kThemeCmd, cli::kThemeCmd.name, {argv + 1, static_cast<std::size_t>(argc - 1)});
  if (!args) {
    return 1;
  }
  if (args->helpRequested) {
    return 0;
  }
  for (const auto& [flag, value] : args->flagValues) {
    if (flag->longName == "--list-palettes") {
      return listPalettes();
    }
    if (flag->longName == "--list-templates") {
      return listTemplates();
    }
  }

  const auto option = [&](std::string_view name) -> std::optional<std::string> {
    if (!args->has(name)) {
      return std::nullopt;
    }
    return std::string(args->value(name));
  };
  std::optional<std::string> imagePath;
  if (!args->positionals.empty()) {
    imagePath.emplace(args->positionals.front());
  }
  if (args->has("--preview-schemes")) {
    if (!imagePath) {
      std::println(stderr, "pollen-theme: --preview-schemes needs an image");
      return 1;
    }
    return previewSchemes(*imagePath);
  }
  const auto imagePathMeta = option("--image-path");
  const auto schemeTypeMeta = option("--scheme-type");
  const auto builtinName = option("--builtin");
  const auto communityName = option("--community");
  const auto customName = option("--custom");
  const std::optional<std::filesystem::path> paletteJsonPath = option("--palette-json");
  const auto schemeName = args->valueOr("--scheme", kDefaultSchemeName);
  Variant variant = Variant::Both;
  for (const auto& [flag, value] : args->flagValues) {
    if (flag->longName == "--dark") {
      variant = Variant::Dark;
    }
    if (flag->longName == "--light") {
      variant = Variant::Light;
    }
    if (flag->longName == "--both") {
      variant = Variant::Both;
    }
  }
  const auto defaultMode = args->valueOr("--default-mode", "dark");
  const bool pureBlack = args->has("--pure-black");
  const bool highContrast = args->has("--high-contrast");
  const bool standardTerminalColors = args->value("--terminal-colors") == "standard";
  const bool applyBuiltinTemplates = args->has("--apply-templates");
  const bool skipHooksWhenUnchanged = args->has("--skip-hooks-when-unchanged");
  const auto undoBuiltinId = option("--undo-builtin");
  const std::optional<std::filesystem::path> undoConfig = option("--undo-config");
  if (undoBuiltinId && undoConfig) {
    std::println(stderr, "pollen-theme: choose either --undo-builtin or --undo-config");
    return 1;
  }
  const auto iconTheme = args->value("--icon-theme");
  const auto contextPath = option("--desktop-context");
  TemplateTrace trace;
  // A bad input must not discard the read sets of the other entries (testAppearanceRefresh).
  const auto finish = [&](int status) {
    if (contextPath) {
      std::println("{}", json(trace.reads).dump());
    }
    return status;
  };
  const std::optional<std::filesystem::path> baseDir = option("--base-dir");
  const std::optional<std::filesystem::path> configTablePath = option("--config-table");
  const std::optional<std::filesystem::path> configPath = option("--config");
  std::vector<std::pair<std::filesystem::path, std::filesystem::path>> renders;
  for (auto value : args->values("--render")) {
    auto pair = parseRenderPair(value);
    if (!pair) {
      std::println(stderr, "pollen-theme: invalid --render value '{}' (expected in:out)", value);
      return 1;
    }
    renders.push_back(std::move(*pair));
  }

  const int sourceCount = (imagePath ? 1 : 0)
      + (builtinName ? 1 : 0)
      + (communityName ? 1 : 0)
      + (customName ? 1 : 0)
      + (paletteJsonPath ? 1 : 0);
  if (sourceCount != 1) {
    std::println(
        stderr,
        "pollen-theme: provide exactly one of <image>, --builtin <name>, --community <name>, --custom <name>, or "
        "--palette-json <path>"
    );
    return 1;
  }

  const auto scheme = schemeFromString(schemeName);
  if (!scheme) {
    std::println(stderr, "pollen-theme: unknown scheme '{}'", schemeName);
    return 1;
  }

  GeneratedPalette outPalette;
  if (paletteJsonPath) {
    std::ifstream in(*paletteJsonPath);
    if (!in) {
      std::println(stderr, "pollen-theme: failed to open palette JSON '{}'", paletteJsonPath->string());
      return 1;
    }
    const auto doc = json::parse(in, nullptr, false);
    auto decoded = parseGeneratedPalette(doc);
    if (!decoded) {
      std::println(stderr, "pollen-theme: invalid palette JSON '{}'", paletteJsonPath->string());
      return 1;
    }
    outPalette = std::move(*decoded);
  } else if (builtinName) {
    const auto* builtin = findBuiltinPalette(*builtinName);
    if (builtin == nullptr) {
      std::println(stderr, "pollen-theme: unknown built-in palette '{}'", *builtinName);
      return 1;
    }
    outPalette = expandBuiltinPalette(*builtin);
  } else if (communityName || customName) {
    const auto path = communityName ? communityPalettePath(*communityName) : customPalettePath(*customName);
    const auto parsed = parsePaletteFile(path);
    if (!parsed) {
      std::println(stderr, "pollen-theme: failed to load palette '{}'", path.string());
      return 1;
    }
    outPalette = expandFixedPalettes(parsed->dark.palette, parsed->light.palette);
    applyTerminalPalette(outPalette.dark, parsed->dark.terminal);
    applyTerminalPalette(outPalette.light, parsed->light.terminal);
    synthesizeTerminalPaletteTokens(outPalette);
  } else {
    auto loaded = loadAndResize(*imagePath, *scheme);
    if (!loaded) {
      std::println(stderr, "pollen-theme: {}", loaded.error());
      return 1;
    }
    auto generated = generate(loaded->rgb, *scheme);
    if (!generated) {
      std::println(stderr, "pollen-theme: {}", generated.error());
      return 1;
    }
    outPalette = std::move(*generated);
  }

  if (standardTerminalColors) {
    applyStandardTerminalColors(outPalette);
  }
  if (pureBlack) {
    applyPureBlackDark(outPalette);
  }
  if (highContrast) {
    applyHighContrast(outPalette);
  }

  if (undoBuiltinId || undoConfig || applyBuiltinTemplates || configPath || !renders.empty()) {
    TemplateEngine::Options options;
    options.inheritHookProcessGroup = true;
    options.defaultMode = defaultMode;
    options.imagePath = imagePathMeta.value_or(imagePath.value_or(""));
    options.schemeType = schemeTypeMeta.value_or(std::string(schemeToString(*scheme)));
    options.iconTheme = iconTheme;
    options.skipHooksWhenUnchanged = skipHooksWhenUnchanged;
    if (configTablePath) {
      try {
        options.configTable = std::make_shared<const toml::table>(toml::parse_file(configTablePath->string()));
      } catch (const toml::parse_error& err) {
        std::println(stderr, "pollen-theme: failed to parse '{}': {}", configTablePath->string(), err.what());
        return 1;
      }
    } else {
      options.configTable = std::make_shared<const toml::table>();
    }

    if (contextPath) {
      try {
        auto context = toml::parse_file(*contextPath);
        if (const auto* refresh = context["refresh"].as_array()) {
          trace.refresh.emplace();
          for (const auto& entry : *refresh) {
            const auto* id = entry.as_string();
            if (!id) {
              std::println(stderr, "pollen-theme: expected a template name in refresh");
              return 1;
            }
            trace.refresh->insert(id->get());
          }
        } else if (context.contains("refresh")) {
          std::println(stderr, "pollen-theme: expected an array of template names for refresh");
          return 1;
        }
        context.erase("refresh");
        options.appearance = std::make_shared<const toml::table>(std::move(context));
      } catch (const toml::parse_error& err) {
        std::println(stderr, "pollen-theme: failed to parse '{}': {}", *contextPath, err.what());
        return 1;
      }
    }

    if (undoBuiltinId || undoConfig) {
      const auto path = undoConfig ? *undoConfig : paths::assetPath("templates/builtin.toml");
      return undoTemplates(path, undoBuiltinId, outPalette, std::move(options));
    }
    if (!renders.empty()) {
      TemplateEngine engine(TemplateEngine::makeThemeData(outPalette), options);
      for (const auto& [in, out] : renders) {
        const auto res = engine.renderFile(in, out);
        if (!res.success || res.errorCount > 0) {
          std::println(stderr, "pollen-theme: failed to render '{}' -> '{}'", in.string(), out.string());
          return 1;
        }
      }
    }
    if (applyBuiltinTemplates) {
      TemplateEngine::Options builtinOptions = options;
      for (auto id : args->values("--builtin-id")) {
        builtinOptions.enabledTemplates.emplace(id);
      }
      trace.prefix = "builtin/";
      TemplateConfigRunner builtinRunner(
          TemplateEngine::makeThemeData(outPalette), std::move(builtinOptions), contextPath ? &trace : nullptr
      );
      const auto builtinPath = paths::assetPath("templates/builtin.toml");
      if (!builtinRunner.processConfigFile(builtinPath)) {
        std::println(stderr, "pollen-theme: failed to apply built-in templates from '{}'", builtinPath.string());
        return finish(1);
      }
    }
    if (configPath) {
      for (auto id : args->values("--gtk-extension")) {
        options.gtkExtensions.emplace(id);
      }
      trace.prefix = "config/";
      TemplateConfigRunner runner(TemplateEngine::makeThemeData(outPalette), options, contextPath ? &trace : nullptr);
      if (baseDir) {
        try {
          const toml::table parsed = toml::parse_file(configPath->string());
          if (!runner.processConfigTable(parsed, *baseDir / "config.toml")) {
            std::println(stderr, "pollen-theme: failed to process template config '{}'", configPath->string());
            return finish(1);
          }
        } catch (const toml::parse_error& err) {
          std::println(stderr, "pollen-theme: failed to parse '{}': {}", configPath->string(), err.what());
          return finish(1);
        }
      } else if (!runner.processConfigFile(*configPath)) {
        std::println(stderr, "pollen-theme: failed to process template config '{}'", configPath->string());
        return finish(1);
      }
    }
  }

  if (!contextPath) {
    std::println("{}", toJson(outPalette, *scheme, variant));
  }
  return finish(0);
}
