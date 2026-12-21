#include "app/shell_identity.h"
#include "core/files/resource_paths.h"
#include "render/codecs/codecs.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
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

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

  using namespace pollen::desktop::theme;
  using json = nlohmann::json;

  void printUsage() {
    std::println(
        "Usage:\n"
        "  pollen-theme <image> [options]\n"
        "  pollen-theme --builtin <name> [options]\n"
        "  pollen-theme --custom <name> [options]\n"
        "  pollen-theme --list-palettes\n"
        "  pollen-theme --list-templates\n"
        "\n"
        "Options:\n"
        "  --scheme <name>                 Color scheme (default: m3-content)\n"
        "  --dark | --light | --both       JSON output variant (default: both)\n"
        "  --default-mode <dark|light>     Default mode for templates (default: dark)\n"
        "  --pure-black                    Anchor dark surfaces to pure black\n"
        "  --high-contrast                 Boost contrast against surfaces\n"
        "  --terminal-colors <mode>        palette or standard (default: palette)\n"
        "  --icon-theme <name>             Icon theme name for templates\n"
        "  --palette-json <path>           Load precomputed dark/light palette JSON\n"
        "  --image-path <path>             Wallpaper path metadata for templates\n"
        "  --scheme-type <name>            Template scheme_type metadata (defaults to --scheme)\n"
        "  --render <in>:<out>             Render a single template file (repeatable)\n"
        "  --apply-templates               Render built-in templates to pollen-theme.<ext>\n"
        "  --builtin-id <id>               Filter built-in templates (repeatable)\n"
        "  --undo-builtin <id>             Run one built-in template's undo hook instead of rendering\n"
        "  --skip-hooks-when-unchanged     Skip template hooks whose output did not change\n"
        "  --base-dir <path>               Base directory for resolving relative paths in --config\n"
        "  --config-table <path>           Effective config TOML snapshot for {{ config.* }}\n"
        "  --config <path>                 Render templates declared in a user TOML file"
    );
  }

  int undoBuiltin(const std::string& id, const GeneratedPalette& palette, TemplateEngine::Options options) {
    const auto path = paths::assetPath("templates/builtin.toml");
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
    const auto* entry = (*templates)[id].as_table();
    if (!entry) {
      std::println(stderr, "pollen-theme: cannot undo unknown built-in template '{}'", id);
      return 0;
    }
    const auto* hook = entry->get_as<std::string>("undo_hook");
    if (!hook) {
      return 0;
    }

    options.verbose = true;
    options.configDir = path.parent_path().string();
    options.configFile = path.string();
    TemplateEngine engine(TemplateEngine::makeThemeData(palette), std::move(options));
    const auto rendered = engine.render(hook->get());
    if (rendered.errorCount != 0 || rendered.text.empty()) {
      // Retrying cannot fix a hook that does not render.
      std::println(stderr, "pollen-theme: failed to render undo hook for built-in template '{}'", id);
      return 0;
    }
    // Keep the hook in the helper's process group so desktop shutdown can cancel it.
    ::execl("/bin/sh", "/bin/sh", "-lc", rendered.text.c_str(), nullptr);
    std::perror("pollen-theme: failed to execute undo hook");
    return 1;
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
  setApplicationIdentity(shellApplicationIdentity());
  codecs::installImageDecoder();
  std::optional<std::string> imagePath;
  std::optional<std::string> imagePathMeta;
  std::optional<std::string> schemeTypeMeta;
  std::optional<std::string> builtinName;
  std::optional<std::string> customName;
  std::optional<std::filesystem::path> paletteJsonPath;
  std::string schemeName{pollen::desktop::theme::kDefaultSchemeName};
  Variant variant = Variant::Both;
  std::string defaultMode = "dark";
  bool pureBlack = false;
  bool highContrast = false;
  bool standardTerminalColors = false;
  bool applyBuiltinTemplates = false;
  bool skipHooksWhenUnchanged = false;
  std::vector<std::string> builtinIds;
  std::optional<std::string> undoBuiltinId;
  std::string iconTheme;
  std::optional<std::filesystem::path> baseDir;
  std::optional<std::filesystem::path> configTablePath;
  std::optional<std::filesystem::path> configPath;
  std::vector<std::pair<std::filesystem::path, std::filesystem::path>> renders;

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    auto nextValue = [&](std::string_view flag) -> std::optional<std::string_view> {
      if (i + 1 >= argc) {
        std::println(stderr, "pollen-theme: missing value for {}", flag);
        return std::nullopt;
      }
      return std::string_view(argv[++i]);
    };

    if (arg == "-h" || arg == "--help") {
      printUsage();
      return 0;
    }
    if (arg == "--list-palettes") {
      return listPalettes();
    }
    if (arg == "--list-templates") {
      return listTemplates();
    }
    if (arg == "--dark") {
      variant = Variant::Dark;
    } else if (arg == "--light") {
      variant = Variant::Light;
    } else if (arg == "--both") {
      variant = Variant::Both;
    } else if (arg == "--pure-black") {
      pureBlack = true;
    } else if (arg == "--high-contrast") {
      highContrast = true;
    } else if (arg == "--apply-templates") {
      applyBuiltinTemplates = true;
    } else if (arg == "--skip-hooks-when-unchanged") {
      skipHooksWhenUnchanged = true;
    } else if (arg == "--palette-json") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      paletteJsonPath = std::filesystem::path(*v);
    } else if (arg == "--image-path") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      imagePathMeta = std::string(*v);
    } else if (arg == "--scheme-type") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      schemeTypeMeta = std::string(*v);
    } else if (arg == "--base-dir") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      baseDir = std::filesystem::path(*v);
    } else if (arg == "--config-table") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      configTablePath = std::filesystem::path(*v);
    } else if (arg == "--undo-builtin") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      undoBuiltinId = std::string(*v);
    } else if (arg == "--builtin-id") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      builtinIds.emplace_back(*v);
    } else if (arg == "--builtin") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      builtinName = std::string(*v);
    } else if (arg == "--custom") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      customName = std::string(*v);
    } else if (arg == "--scheme") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      schemeName = std::string(*v);
    } else if (arg == "--default-mode") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      if (*v != "dark" && *v != "light") {
        std::println(stderr, "pollen-theme: invalid --default-mode '{}' (expected dark or light)", *v);
        return 1;
      }
      defaultMode = std::string(*v);
    } else if (arg == "--terminal-colors") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      if (*v == "standard") {
        standardTerminalColors = true;
      } else if (*v == "palette") {
        standardTerminalColors = false;
      } else {
        std::println(stderr, "pollen-theme: invalid --terminal-colors '{}' (expected palette or standard)", *v);
        return 1;
      }
    } else if (arg == "--icon-theme") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      iconTheme = std::string(*v);
    } else if (arg == "--config" || arg == "-c") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      configPath = std::filesystem::path(*v);
    } else if (arg == "--render" || arg == "-r") {
      auto v = nextValue(arg);
      if (!v) {
        return 1;
      }
      auto pair = parseRenderPair(*v);
      if (!pair) {
        std::println(stderr, "pollen-theme: invalid --render value '{}' (expected in:out)", *v);
        return 1;
      }
      renders.push_back(std::move(*pair));
    } else if (arg.starts_with("-")) {
      std::println(stderr, "pollen-theme: unknown option '{}'", arg);
      return 1;
    } else if (!imagePath) {
      imagePath = std::string(arg);
    } else {
      std::println(stderr, "pollen-theme: unexpected argument '{}'", arg);
      return 1;
    }
  }

  const int sourceCount =
      (imagePath ? 1 : 0) + (builtinName ? 1 : 0) + (customName ? 1 : 0) + (paletteJsonPath ? 1 : 0);
  if (sourceCount != 1) {
    std::println(
        stderr,
        "pollen-theme: provide exactly one of <image>, --builtin <name>, --custom <name>, or --palette-json <path>"
    );
    return 1;
  }

  const auto scheme = schemeFromString(schemeName);
  if (!scheme) {
    std::println(stderr, "pollen-theme: unknown scheme '{}'", schemeName);
    return 1;
  }

  auto parseTokenMap = [](const json& obj, std::unordered_map<std::string, std::uint32_t>& out) -> bool {
    if (!obj.is_object()) {
      return false;
    }
    for (const auto& [key, val] : obj.items()) {
      if (!val.is_string()) {
        continue;
      }
      const auto& hex = val.get_ref<const std::string&>();
      if (hex.size() != 7 || hex[0] != '#') {
        continue;
      }
      unsigned int rgb = 0;
      if (std::sscanf(hex.c_str() + 1, "%6x", &rgb) == 1) {
        out[key] = 0xff000000U | static_cast<std::uint32_t>(rgb);
      }
    }
    return !out.empty();
  };

  GeneratedPalette outPalette;
  if (paletteJsonPath) {
    std::ifstream in(*paletteJsonPath);
    if (!in) {
      std::println(stderr, "pollen-theme: failed to open palette JSON '{}'", paletteJsonPath->string());
      return 1;
    }
    const auto doc = json::parse(in, nullptr, false);
    if (doc.is_discarded()
        || !doc.contains("dark")
        || !doc.contains("light")
        || !parseTokenMap(doc["dark"], outPalette.dark)
        || !parseTokenMap(doc["light"], outPalette.light)) {
      std::println(stderr, "pollen-theme: invalid palette JSON '{}'", paletteJsonPath->string());
      return 1;
    }
  } else if (builtinName) {
    const auto* builtin = findBuiltinPalette(*builtinName);
    if (builtin == nullptr) {
      std::println(stderr, "pollen-theme: unknown built-in palette '{}'", *builtinName);
      return 1;
    }
    outPalette = expandBuiltinPalette(*builtin);
  } else if (customName) {
    const auto path = customPalettePath(*customName);
    const auto parsed = parsePaletteFile(path);
    if (!parsed) {
      std::println(stderr, "pollen-theme: failed to load custom palette '{}'", *customName);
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

  if (undoBuiltinId || applyBuiltinTemplates || configPath || !renders.empty()) {
    TemplateEngine::Options options;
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

    if (undoBuiltinId) {
      return undoBuiltin(*undoBuiltinId, outPalette, std::move(options));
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
      builtinOptions.enabledTemplates.insert(builtinIds.begin(), builtinIds.end());
      TemplateConfigRunner builtinRunner(TemplateEngine::makeThemeData(outPalette), std::move(builtinOptions));
      const auto builtinPath = paths::assetPath("templates/builtin.toml");
      if (!builtinRunner.processConfigFile(builtinPath)) {
        std::println(stderr, "pollen-theme: failed to apply built-in templates from '{}'", builtinPath.string());
        return 1;
      }
    }
    if (configPath) {
      TemplateConfigRunner runner(TemplateEngine::makeThemeData(outPalette), options);
      if (baseDir) {
        try {
          const toml::table parsed = toml::parse_file(configPath->string());
          if (!runner.processConfigTable(parsed, *baseDir / "config.toml")) {
            std::println(stderr, "pollen-theme: failed to process template config '{}'", configPath->string());
            return 1;
          }
        } catch (const toml::parse_error& err) {
          std::println(stderr, "pollen-theme: failed to parse '{}': {}", configPath->string(), err.what());
          return 1;
        }
      } else if (!runner.processConfigFile(*configPath)) {
        std::println(stderr, "pollen-theme: failed to process template config '{}'", configPath->string());
        return 1;
      }
    }
  }

  std::println("{}", toJson(outPalette, *scheme, variant));
  return 0;
}
