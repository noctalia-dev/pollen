#include "theme/generator/template/template_config_runner.h"

#include "config/atomic_file.h"
#include "config/toml.h" // IWYU pragma: keep
#include "core/log.h"
#include "system/process/process.h"
#include "theme/generator/color.h"
#include "theme/generator/hook_runner.h"
#include "theme/generator/kde_color_scheme.h"
#include "theme/generator/material/dynamic_scheme.h"
#include "theme/generator/template/template_filters.h"
#include "theme/gtk_extensions.h"
#include "theme/palette.h"
#include "theme/template_reload.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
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
      std::optional<TemplateReload> reload;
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

    std::filesystem::path resolveConfigPath(const std::filesystem::path& configPath, const std::string& path) {
      std::filesystem::path expanded = FileUtils::expandUserPath(FileUtils::expandXdgBaseDir(path));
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
      if (const auto* reload = tpl.get("reload")) {
        entry.reload = parseTemplateReload(*reload);
        if (!entry.reload) {
          kLog.warn("invalid reload for template {}; skipping reload", name);
        }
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

    void runReload(const TemplateReload& reload, std::string_view name, process::RunOptions options) {
      if (!reload.process.empty()) {
        std::error_code ec;
        const auto uid = ::getuid();
        const auto self = ::getpid();
        const auto expected = reload.process + '\n';
        bool found = false;
        for (std::filesystem::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
          const auto& path = it->path();
          const auto number = path.filename().string();
          pid_t pid;
          const auto parsed = std::from_chars(number.data(), number.data() + number.size(), pid);
          if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || pid == self) {
            continue;
          }
          const auto matches = [&] {
            struct stat info{};
            if (::stat(path.c_str(), &info) != 0 || info.st_uid != uid) {
              return false;
            }
            std::ifstream comm(path / "comm");
            std::string value;
            return std::getline(comm, value, '\0') && value == expected;
          };
          if (!matches()) {
            continue;
          }
          found = true;
          if (!reload.command.empty()) {
            break;
          }
          // Pin the target and recheck its identity in case the PID was reused.
          const int fd = static_cast<int>(::syscall(SYS_pidfd_open, pid, 0U));
          if (fd < 0) {
            if (errno != ESRCH) {
              kLog.warn("cannot open pid {} for template {} reload: errno {}", pid, name, errno);
            }
            continue;
          }
          if (matches()
              && ::syscall(SYS_pidfd_send_signal, fd, reload.signalNumber(), nullptr, 0U) < 0
              && errno != ESRCH) {
            kLog.warn("cannot send {} to pid {} for template {}: errno {}", reload.signal, pid, name, errno);
          }
          ::close(fd);
        }
        if (ec) {
          kLog.warn("cannot scan processes for template {} reload: {}", name, ec.message());
        }
        if (!found || reload.command.empty()) {
          return;
        }
      }
      options.timeout = std::chrono::seconds(5);
      options.maxOutputBytes = 4096;
      const auto result = process::runSync(reload.command, options);
      if (!result) {
        kLog.warn(
            "reload for template {} failed (exit {}): {}", name, result.exitCode,
            result.timedOut ? "timeout" : result.err
        );
      }
    }
    bool shouldSkipTemplateOutput(const ParsedTemplateEntry& entry, const std::string& outputPath) {
      if (!entry.requiresPath.empty() || !entry.gateOutputsByClientRoot) {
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

  TemplateConfigRunner::TemplateConfigRunner(
      TemplateEngine::ThemeData themeData, TemplateEngine::Options options, TemplateTrace* trace
  )
      : m_themeData(std::move(themeData)), m_options(std::move(options)), m_trace(trace) {}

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
      if (tpl == nullptr || !(*tpl)["enabled"].value_or(true)) {
        continue;
      }
      if (auto entry = parseTemplateEntry(configPath, templateName.str(), *tpl, m_options.defaultMode)) {
        if (const auto gtk = (*tpl)[kGtkExtension].value<std::string>()) {
          const auto* catalog = root["catalog"].as_table();
          if (!isGtkTemplate(*gtk) || !m_options.gtkExtensions.contains(*gtk) || !catalog || catalog->empty()) {
            continue;
          }
          const auto path = gtkExtensionPath(*gtk, catalog->begin()->first.str(), templateName.str());
          entry->outputPaths = {resolveConfigPath(configPath, path).string()};
        }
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

      if (!entry.requiresPath.empty() && !pathExists(entry.requiresPath)) {
        continue;
      }

      TemplateEngine::Options renderOptions = m_options;
      if (m_trace) {
        const auto key = m_trace->prefix + entry.name;
        // Filter after multi-client gating, but before any dynamic paths or pre-hooks (testAppearanceRefresh).
        if (m_trace->refresh && !m_trace->refresh->contains(key)) {
          continue;
        }
        renderOptions.reads = &m_trace->reads[key];
      }
      renderOptions.configDir = configPath.has_parent_path() ? configPath.parent_path().string() : "";
      renderOptions.configFile = configPath.string();
      renderOptions.closestColor.clear();
      if (!entry.compareTo.empty() && !entry.colorsToCompare.empty()) {
        const auto compareRendered = TemplateEngine(m_themeData, renderOptions).render(entry.compareTo);
        if (compareRendered.errorCount == 0) {
          renderOptions.closestColor = filters::findClosestColor(compareRendered.text, entry.colorsToCompare);
        }
      }

      // Dynamic path commands are user commands too, so the shutdown flag bounds them like hooks.
      process::RunOptions commandOptions;
      commandOptions.cancel = renderOptions.hookCancel;
      commandOptions.inheritProcessGroup = renderOptions.inheritHookProcessGroup;

      std::string effectiveInput = entry.inputPath;
      if (!entry.inputPathDynamic.empty()) {
        const auto cmdRendered = TemplateEngine(m_themeData, renderOptions).render(entry.inputPathDynamic);
        if (cmdRendered.errorCount == 0 && !cmdRendered.text.empty()) {
          const auto dynResult = process::runSync(cmdRendered.text, commandOptions);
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
        const auto result = cmdRendered.errorCount == 0 && !cmdRendered.text.empty()
            ? process::runSync(cmdRendered.text, commandOptions)
            : process::RunResult{};
        if (result) {
          appendPathsFromDynamicStdout(configPath, effectiveOutputs, result.out);
        } else if (effectiveOutputs.empty()) {
          kLog.warn("failed to resolve output paths for template {}: {}", entry.name, result.err);
          ok = false;
          continue;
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

        if (async && renderOptions.hookRunner != nullptr) {
          renderOptions.hookRunner->enqueue(hookRendered.text, renderOptions.generation);
        } else {
          // A started hook is allowed to finish (a supersede waits it out; killing
          // mid-write could corrupt an app's config). Only the shutdown flag, raised
          // after the caller's grace period, terminates its process group.
          const process::RunResult result = process::runSync(hookRendered.text, commandOptions);
          if (!result && !(renderOptions.hookCancel && renderOptions.hookCancel->load())) {
            const std::string message = result.err.empty()
                ? std::format("hook failed with exit code {}", result.exitCode)
                : StringUtils::trim(result.err);
            kLog.warn("hook for template {} failed: {}", entry.name, message);
          }
        }
      };

      auto runPostAction = [&] {
        if (entry.postAction.empty()) {
          return true;
        }
        if (entry.postAction != "kde-color-scheme") {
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

        const KdeColorSchemeApplyResult result = applyKdeColorScheme(effectiveOutputs.front());
        if (!result.success) {
          kLog.warn("post action '{}' for template {} failed: {}", entry.postAction, entry.name, result.error);
          return false;
        }
        if (!result.notificationError.empty()) {
          kLog.warn("applied KDE color scheme but failed to notify applications: {}", result.notificationError);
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
        } else if (anyWrote && entry.reload) {
          runReload(*entry.reload, entry.name, commandOptions);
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
