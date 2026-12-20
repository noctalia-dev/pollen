#include "theme/template/template_config_runner.h"

#include "config/atomic_file.h"
#include "config/toml.h" // IWYU pragma: keep
#include "core/log.h"
#include "system/process/process.h"
#include "theme/color.h"
#include "theme/firefox_theme/firefox_theme.h"
#include "theme/hook_runner.h"
#include "theme/kde_color_scheme.h"
#include "theme/material/dynamic_scheme.h"
#include "theme/palette.h"
#include "theme/template/template_filters.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pollen::desktop::theme {

  namespace {
    constexpr Logger kLog("template_config_runner");

    constexpr std::array<std::string_view, 2> kTemplateModes = {"dark", "light"};

    struct InputPathModes {
      std::string dark;
      std::string light;
    };

    struct ParsedTemplateEntry {
      std::string name;
      std::string inputPath;
      std::vector<std::string> outputPaths;
      // Rendered like hooks, then run via sh -lc; non-comment stdout lines become extra output paths.
      std::string outputPathDynamic;
      std::string inputPathDynamic;
      std::string compareTo;
      std::vector<filters::CompareColorEntry> colorsToCompare;
      std::string preHook;
      std::string postHook;
      std::string postAction;
      // When set, skip outputs if this path does not exist (explicit install check).
      std::string requiresPath;
      // When true, skip each output whose inferred client config root is missing.
      bool gateOutputsByClientRoot = false;
      int index = 0;
      // False runs post_hook inline, after every background hook started so far has
      // finished. For entries whose hook must not overlap with another one.
      bool hookAsync = true;
    };

    bool pathExists(const std::filesystem::path& path) {
      std::error_code ec;
      return std::filesystem::exists(path, ec);
    }

    void markMultiClientGatedEntries(std::vector<ParsedTemplateEntry>& entries) {
      std::unordered_map<std::string, std::unordered_set<std::string>> rootsByInputKey;
      for (const ParsedTemplateEntry& entry : entries) {
        if (entry.inputPath.empty()) {
          continue;
        }
        for (const std::string& output : entry.outputPaths) {
          if (auto root = FileUtils::inferClientConfigRoot(std::filesystem::path(output))) {
            rootsByInputKey[entry.inputPath].insert(root->string());
          }
        }
      }

      for (ParsedTemplateEntry& entry : entries) {
        if (entry.inputPath.empty()) {
          continue;
        }
        const auto it = rootsByInputKey.find(entry.inputPath);
        if (it != rootsByInputKey.end() && it->second.size() > 1) {
          entry.gateOutputsByClientRoot = true;
        }
      }
    }

  } // namespace

  namespace {

    material::Variant customColorVariant(std::string_view schemeType) {
      if (schemeType == "tonal-spot") {
        return material::Variant::TonalSpot;
      }
      if (schemeType == "fruit-salad") {
        return material::Variant::FruitSalad;
      }
      if (schemeType == "rainbow") {
        return material::Variant::Rainbow;
      }
      if (schemeType == "monochrome") {
        return material::Variant::Monochrome;
      }
      return material::Variant::Content;
    }

    std::string harmonizeHex(std::string_view srcHex, std::string_view targetHex) {
      const Color src = Color::fromHex(srcHex);
      const Color target = Color::fromHex(targetHex);
      material::Hct srcHct(src.toArgb());
      material::Hct targetHct(target.toArgb());
      double diff = targetHct.hue() - srcHct.hue();
      if (diff > 180.0) {
        diff -= 360.0;
      } else if (diff < -180.0) {
        diff += 360.0;
      }
      double rotation = std::min(std::fabs(diff) * 0.5, 15.0);
      if (diff < 0.0) {
        rotation = -rotation;
      }
      material::Hct result(std::fmod(srcHct.hue() + rotation + 360.0, 360.0), srcHct.chroma(), srcHct.tone());
      return Color::fromArgb(result.argb()).toHex();
    }

    std::vector<filters::CompareColorEntry> parseColorsToCompare(const toml::node* node) {
      std::vector<filters::CompareColorEntry> out;
      const toml::array* arr = node == nullptr ? nullptr : node->as_array();
      if (arr == nullptr) {
        return out;
      }
      for (const auto& item : *arr) {
        const toml::table* tbl = item.as_table();
        if (tbl == nullptr) {
          continue;
        }
        const auto* name = tbl->get_as<std::string>("name");
        const auto* color = tbl->get_as<std::string>("color");
        if (name && color) {
          out.push_back(filters::CompareColorEntry{name->get(), color->get()});
        }
      }
      return out;
    }

    std::optional<InputPathModes> parseInputPathModes(const toml::table& tpl) {
      const toml::table* tbl = tpl["input_path_modes"].as_table();
      if (tbl == nullptr) {
        return std::nullopt;
      }
      const auto* dark = tbl->get_as<std::string>("dark");
      const auto* light = tbl->get_as<std::string>("light");
      if (!dark || !light) {
        return std::nullopt;
      }
      return InputPathModes{.dark = dark->get(), .light = light->get()};
    }

    std::vector<std::string> parseOutputPaths(const toml::node* node) {
      std::vector<std::string> out;
      if (node == nullptr) {
        return out;
      }
      if (const toml::value<std::string>* str = node->as_string()) {
        out.push_back(str->get());
        return out;
      }
      const toml::array* arr = node->as_array();
      if (arr == nullptr) {
        return out;
      }
      out.reserve(arr->size());
      for (const auto& item : *arr) {
        if (const toml::value<std::string>* str = item.as_string()) {
          out.push_back(str->get());
        }
      }
      return out;
    }

    // Expand a leading XDG base-directory token (e.g. "$XDG_CONFIG_HOME") to its
    // value per the XDG Base Directory spec: the env var if set, else the
    // spec-defined default under $HOME. Naming the spec variable directly keeps
    // output paths spec-correct instead of baking in a "~/.config" fallback that
    // ignores a relocated config/data/cache home. If the base can't be resolved
    // (no env var and no $HOME), the token is left intact so the bad path
    // surfaces rather than silently landing somewhere wrong.
    std::string expandXdgBaseDir(const std::string& path) {
      struct XdgBase {
        std::string_view token;
        std::string_view envVar;
        std::string_view homeDefault; // relative to $HOME
      };
      static constexpr std::array<XdgBase, 4> kBases = {{
          {"$XDG_CONFIG_HOME", "XDG_CONFIG_HOME", ".config"},
          {"$XDG_DATA_HOME", "XDG_DATA_HOME", ".local/share"},
          {"$XDG_STATE_HOME", "XDG_STATE_HOME", ".local/state"},
          {"$XDG_CACHE_HOME", "XDG_CACHE_HOME", ".cache"},
      }};
      for (const XdgBase& b : kBases) {
        if (!path.starts_with(b.token)) {
          continue;
        }
        if (path.size() != b.token.size() && path[b.token.size()] != '/') {
          continue;
        }
        std::string base;
        if (const char* env = std::getenv(std::string(b.envVar).c_str()); env != nullptr && env[0] != '\0') {
          base = env;
        } else if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
          base = std::string(home) + "/" + std::string(b.homeDefault);
        } else {
          return path;
        }
        return base + path.substr(b.token.size());
      }
      return path;
    }

    std::filesystem::path resolveConfigPath(const std::filesystem::path& configPath, const std::string& path) {
      std::filesystem::path expanded = FileUtils::expandUserPath(expandXdgBaseDir(path));
      if (expanded.is_absolute()) {
        return expanded;
      }
      const std::filesystem::path base =
          configPath.has_parent_path() ? configPath.parent_path() : std::filesystem::path{};
      return base / expanded;
    }

    void appendPathsFromDynamicStdout(
        const std::filesystem::path& configPath, std::vector<std::string>& outputs, const std::string& stdoutText
    ) {
      std::string_view remaining(stdoutText);
      while (!remaining.empty()) {
        const std::size_t nl = remaining.find('\n');
        const std::string_view line = nl == std::string_view::npos ? remaining : remaining.substr(0, nl);
        remaining = nl == std::string_view::npos ? std::string_view{} : remaining.substr(nl + 1);
        std::string trimmed = StringUtils::trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
          continue;
        }
        outputs.push_back(resolveConfigPath(configPath, trimmed).string());
      }
    }

    std::optional<ParsedTemplateEntry> parseTemplateEntry(
        const std::filesystem::path& configPath, std::string_view name, const toml::table& tpl,
        std::string_view defaultMode
    ) {
      std::string inputPath;
      if (const auto modes = parseInputPathModes(tpl)) {
        inputPath = defaultMode == "light" ? modes->light : modes->dark;
      } else if (const auto* input = tpl.get_as<std::string>("input_path")) {
        inputPath = input->get();
      }

      std::string inputPathDynamic;
      if (const auto* ipd = tpl.get_as<std::string>("input_path_dynamic")) {
        inputPathDynamic = ipd->get();
      }

      if (inputPath.empty() && inputPathDynamic.empty()) {
        return std::nullopt;
      }

      ParsedTemplateEntry entry;
      entry.name = std::string(name);

      if (!inputPath.empty()) {
        entry.inputPath = resolveConfigPath(configPath, inputPath).string();
      }

      entry.inputPathDynamic = inputPathDynamic;
      entry.outputPaths = parseOutputPaths(tpl.get("output_path"));
      for (std::string& output : entry.outputPaths) {
        output = resolveConfigPath(configPath, output).string();
      }
      entry.colorsToCompare = parseColorsToCompare(tpl.get("colors_to_compare"));

      if (const auto* compareTo = tpl.get_as<std::string>("compare_to")) {
        entry.compareTo = compareTo->get();
      }
      if (const auto* preHook = tpl.get_as<std::string>("pre_hook")) {
        entry.preHook = preHook->get();
      }
      if (const auto* postHook = tpl.get_as<std::string>("post_hook")) {
        entry.postHook = postHook->get();
      }
      if (const auto* postAction = tpl.get_as<std::string>("post_action")) {
        entry.postAction = postAction->get();
      }
      if (const auto* opd = tpl.get_as<std::string>("output_path_dynamic")) {
        entry.outputPathDynamic = opd->get();
      }
      if (const auto* requiresPath = tpl.get_as<std::string>("requires_path")) {
        entry.requiresPath = resolveConfigPath(configPath, requiresPath->get()).string();
      }
      if (const auto* index = tpl.get_as<int64_t>("index")) {
        entry.index = static_cast<int>(index->get());
      }
      if (const auto* hookAsync = tpl.get_as<bool>("hook_async")) {
        entry.hookAsync = hookAsync->get();
      }
      return entry;
    }

    bool shouldSkipTemplateOutput(const ParsedTemplateEntry& entry, const std::string& outputPath) {
      if (!entry.requiresPath.empty()) {
        return !pathExists(entry.requiresPath);
      }
      if (!entry.gateOutputsByClientRoot) {
        return false;
      }
      const auto root = FileUtils::inferClientConfigRoot(std::filesystem::path(outputPath));
      if (!root) {
        return false;
      }
      return !pathExists(*root);
    }

  } // namespace

  TemplateConfigRunner::TemplateConfigRunner(TemplateEngine::ThemeData themeData)
      : TemplateConfigRunner(std::move(themeData), TemplateEngine::Options{}) {}

  TemplateConfigRunner::TemplateConfigRunner(TemplateEngine::ThemeData themeData, TemplateEngine::Options options)
      : m_themeData(std::move(themeData)), m_options(std::move(options)) {}

  bool TemplateConfigRunner::processConfigFile(const std::filesystem::path& configPath) {
    auto cancelRequested = [this] { return m_options.cancelRequested && m_options.cancelRequested(); };
    if (cancelRequested()) {
      return true;
    }

    toml::table root;
    try {
      root = toml::parse_file(configPath.string());
    } catch (const toml::parse_error&) {
      return false;
    }

    return processConfigTable(root, configPath);
  }

  bool TemplateConfigRunner::processConfigTable(const toml::table& root, const std::filesystem::path& configPath) {
    if (m_options.cancelRequested && m_options.cancelRequested()) {
      return true;
    }

    applyCustomColors(root);
    return processConfigTemplates(root, configPath);
  }

  void TemplateConfigRunner::applyCustomColors(const toml::table& root) {
    if (const toml::table* config = root["config"].as_table()) {
      if (const toml::table* customColors = (*config)["custom_colors"].as_table()) {
        std::string sourceHex;
        if (auto modeIt = m_themeData.find(m_options.defaultMode); modeIt != m_themeData.end()) {
          if (auto it = modeIt->second.find("primary"); it != modeIt->second.end()) {
            sourceHex = it->second;
          } else if (auto it2 = modeIt->second.find("source_color"); it2 != modeIt->second.end()) {
            sourceHex = it2->second;
          }
        }

        for (const auto& [nameNode, valueNode] : *customColors) {
          const std::string name = std::string(nameNode.str());
          std::string darkHex;
          std::string lightHex;
          bool blend = true;

          if (const auto* str = valueNode.as_string()) {
            darkHex = str->get();
            lightHex = darkHex;
          } else if (const auto* tbl = valueNode.as_table()) {
            const auto* colorPtr = tbl->get_as<std::string>("color");
            const auto* colorDarkPtr = tbl->get_as<std::string>("color_dark");
            const auto* colorLightPtr = tbl->get_as<std::string>("color_light");
            const std::string base = colorPtr ? colorPtr->get() : std::string{};
            const std::string darkOverride = colorDarkPtr ? colorDarkPtr->get() : std::string{};
            const std::string lightOverride = colorLightPtr ? colorLightPtr->get() : std::string{};
            // Per mode: prefer its own override, then the shared color, then the other mode.
            auto pick = [](std::initializer_list<const std::string*> candidates) {
              for (const std::string* c : candidates) {
                if (!c->empty()) {
                  return *c;
                }
              }
              return std::string{};
            };
            darkHex = pick({&darkOverride, &base, &lightOverride});
            lightHex = pick({&lightOverride, &base, &darkOverride});
            if (const auto* blendValue = tbl->get_as<bool>("blend")) {
              blend = blendValue->get();
            }
          } else {
            continue;
          }

          // pick() ties dark/light emptiness together, so this also guards lightHex.
          if (darkHex.empty()) {
            continue;
          }

          for (std::string_view mode : kTemplateModes) {
            const std::string& colorHex = (mode == "dark") ? darkHex : lightHex;
            const std::string paletteHex = (blend && !sourceHex.empty()) ? harmonizeHex(colorHex, sourceHex) : colorHex;
            const auto palette = material::primaryPalette(
                material::Hct(Color::fromHex(paletteHex).toArgb()), customColorVariant(m_options.schemeType)
            );

            auto& modeData = m_themeData[std::string(mode)];
            modeData[name + "_source"] = colorHex;
            modeData[name + "_value"] = colorHex;
            if (mode == "dark") {
              modeData[name] = Color::fromArgb(palette.tone(80.0)).toHex();
              modeData["on_" + name] = Color::fromArgb(palette.tone(20.0)).toHex();
              modeData[name + "_container"] = Color::fromArgb(palette.tone(30.0)).toHex();
              modeData["on_" + name + "_container"] = Color::fromArgb(palette.tone(90.0)).toHex();
            } else {
              modeData[name] = Color::fromArgb(palette.tone(40.0)).toHex();
              modeData["on_" + name] = Color::fromArgb(palette.tone(100.0)).toHex();
              modeData[name + "_container"] = Color::fromArgb(palette.tone(90.0)).toHex();
              modeData["on_" + name + "_container"] = Color::fromArgb(palette.tone(10.0)).toHex();
            }
          }
        }
      }
    }
  }

  bool TemplateConfigRunner::processConfigTemplates(const toml::table& root, const std::filesystem::path& configPath) {
    auto cancelRequested = [this] { return m_options.cancelRequested && m_options.cancelRequested(); };
    if (cancelRequested()) {
      return true;
    }

    const toml::table* templates = root["templates"].as_table();
    if (templates == nullptr) {
      return true;
    }

    std::vector<ParsedTemplateEntry> entries;
    entries.reserve(templates->size());
    for (const auto& [templateName, templateNode] : *templates) {
      if (!m_options.enabledTemplates.empty()
          && !m_options.enabledTemplates.contains(std::string(templateName.str()))) {
        continue;
      }
      const toml::table* tpl = templateNode.as_table();
      if (tpl == nullptr) {
        continue;
      }
      if (auto entry = parseTemplateEntry(configPath, templateName.str(), *tpl, m_options.defaultMode)) {
        entries.push_back(std::move(*entry));
      }
    }
    std::ranges::stable_sort(entries, {}, &ParsedTemplateEntry::index);
    markMultiClientGatedEntries(entries);

    bool ok = true;
    for (const ParsedTemplateEntry& entry : entries) {
      if (cancelRequested()) {
        return ok;
      }

      std::string closestColor;
      if (!entry.compareTo.empty() && !entry.colorsToCompare.empty()) {
        TemplateEngine::Options compareOptions = m_options;
        compareOptions.closestColor.clear();
        compareOptions.configDir = configPath.has_parent_path() ? configPath.parent_path().string() : "";
        compareOptions.configFile = configPath.string();
        const auto compareRendered = TemplateEngine(m_themeData, compareOptions).render(entry.compareTo);
        if (compareRendered.errorCount == 0) {
          closestColor = filters::findClosestColor(compareRendered.text, entry.colorsToCompare);
        }
      }

      TemplateEngine::Options renderOptions = m_options;
      renderOptions.closestColor = closestColor;
      renderOptions.configDir = configPath.has_parent_path() ? configPath.parent_path().string() : "";
      renderOptions.configFile = configPath.string();

      // Dynamic path commands are user commands too, so the shutdown flag bounds them like hooks.
      process::RunOptions pathCommandOptions;
      pathCommandOptions.cancel = renderOptions.hookCancel;

      std::string effectiveInput = entry.inputPath;
      if (!entry.inputPathDynamic.empty()) {
        const auto cmdRendered = TemplateEngine(m_themeData, renderOptions).render(entry.inputPathDynamic);
        if (cmdRendered.errorCount == 0 && !cmdRendered.text.empty()) {
          const auto dynResult = process::runSync(cmdRendered.text, pathCommandOptions);
          if (dynResult.exitCode == 0) {
            std::vector<std::string> dynamicInputs;
            appendPathsFromDynamicStdout(configPath, dynamicInputs, dynResult.out);

            if (!dynamicInputs.empty()) {
              effectiveInput = dynamicInputs.front();
            }
          }
        }
      }

      std::vector<std::string> effectiveOutputs = entry.outputPaths;
      if (!entry.outputPathDynamic.empty()) {
        const auto cmdRendered = TemplateEngine(m_themeData, renderOptions).render(entry.outputPathDynamic);
        if (cmdRendered.errorCount == 0 && !cmdRendered.text.empty()) {
          const auto dynResult = process::runSync(cmdRendered.text, pathCommandOptions);
          if (dynResult.exitCode == 0) {
            appendPathsFromDynamicStdout(configPath, effectiveOutputs, dynResult.out);
          }
        }
      }

      auto runHook = [&](const std::string& hook, bool async) {
        if (hook.empty() || cancelRequested()) {
          return;
        }

        const auto hookRendered = TemplateEngine(m_themeData, renderOptions).render(hook);
        if (hookRendered.errorCount != 0 || hookRendered.text.empty()) {
          return;
        }

        HookRunner::FailureCallback onFailure;
        if (renderOptions.hookWarningCallback) {
          onFailure = [callback = renderOptions.hookWarningCallback, name = entry.name](const std::string& message) {
            const std::string diagnostic = StringUtils::trim(message);
            if (diagnostic.starts_with("Warning:")) {
              callback(std::format("{}: {}", name, diagnostic));
            }
          };
        }
        if (async && renderOptions.hookRunner != nullptr) {
          renderOptions.hookRunner->enqueue(hookRendered.text, renderOptions.generation, std::move(onFailure));
        } else {
          // A started hook is allowed to finish (a supersede waits it out; killing
          // mid-write could corrupt an app's config). Only the shutdown flag, raised
          // after the caller's grace period, terminates its process group.
          process::RunOptions opts;
          opts.cancel = renderOptions.hookCancel;
          const process::RunResult result = process::runSync(hookRendered.text, opts);
          if (!result && !(renderOptions.hookCancel && renderOptions.hookCancel->load())) {
            const std::string message = result.err.empty()
                ? std::format("hook failed with exit code {}", result.exitCode)
                : StringUtils::trim(result.err);
            kLog.warn("hook for template {} failed: {}", entry.name, message);
            if (onFailure) {
              onFailure(message);
            }
          }
        }
      };

      auto runPostAction = [&] {
        if (entry.postAction.empty()) {
          return true;
        }
        if (entry.postAction != "kde-color-scheme" && entry.postAction != kFirefoxThemePostAction) {
          kLog.warn("unknown post action '{}' for template {}", entry.postAction, entry.name);
          return false;
        }
        if (effectiveOutputs.size() != 1) {
          kLog.warn(
              "post action '{}' for template {} requires exactly one output, got {}", entry.postAction, entry.name,
              effectiveOutputs.size()
          );
          return false;
        }

        if (entry.postAction == "kde-color-scheme") {
          const KdeColorSchemeApplyResult result = applyKdeColorScheme(effectiveOutputs.front());
          if (!result.success) {
            kLog.warn("post action '{}' for template {} failed: {}", entry.postAction, entry.name, result.error);
            return false;
          }
          if (!result.notificationError.empty()) {
            kLog.warn("applied KDE color scheme but failed to notify applications: {}", result.notificationError);
          }
          return true;
        }

        const FirefoxThemeApplyResult result = applyFirefoxTheme(effectiveOutputs.front(), m_options.defaultMode);
        if (!result.success) {
          kLog.warn("post action '{}' for template {} failed: {}", entry.postAction, entry.name, result.error);
          return false;
        }
        if (!result.warning.empty()) {
          kLog.warn("firefox-theme post action for template {}: {}", entry.name, result.warning);
        }
        return true;
      };

      const bool hasOutputs = !effectiveOutputs.empty();
      if (hasOutputs) {
        runHook(entry.preHook, /*async=*/false);
      }

      bool outputsOk = true;
      bool anyWrote = false;
      for (const std::string& outputPath : effectiveOutputs) {
        if (cancelRequested()) {
          return ok;
        }

        if (shouldSkipTemplateOutput(entry, outputPath)) {
          kLog.debug("skipping template {} -> {} (client not installed)", entry.name, outputPath);
          continue;
        }

        if (effectiveInput.empty()) {
          kLog.warn("failed to resolve input path for template {} -> {}; skipping", entry.name, outputPath);
          outputsOk = false;
          ok = false;
          continue;
        }

        const auto fileResult =
            TemplateEngine(m_themeData, renderOptions).renderFile(effectiveInput, std::filesystem::path(outputPath));
        if (!fileResult.success) {
          outputsOk = false;
          ok = false;
          continue;
        }
        anyWrote = anyWrote || fileResult.wrote;
      }

      if (cancelRequested()) {
        return ok;
      }

      if (hasOutputs && outputsOk && !anyWrote && renderOptions.skipHooksWhenUnchanged) {
        kLog.debug("template {} unchanged; skipping post hook", entry.name);
        continue;
      }

      if ((hasOutputs && outputsOk) || (!hasOutputs && (!entry.postHook.empty() || !entry.postAction.empty()))) {
        if (!runPostAction()) {
          ok = false;
        }
        // An inline post_hook is a barrier: it must not overlap with a background hook
        // started earlier in this run.
        if (!entry.hookAsync && !entry.postHook.empty() && renderOptions.hookRunner != nullptr) {
          renderOptions.hookRunner->waitIdle();
        }
        runHook(entry.postHook, /*async=*/entry.hookAsync);
      }
    }

    return ok;
  }

} // namespace pollen::desktop::theme
