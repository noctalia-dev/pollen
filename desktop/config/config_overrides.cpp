#include "config/atomic_file.h"
#include "config/config_compare.h"
#include "config/config_merge.h"
#include "config/config_parse.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "config/override_table.h"
#include "config/schema/config_schema.h"
#include "config/schema/engine.h"
#include "config/toml_json.h"
#include "config/widget_config.h"
#include "config/widget_setting_overrides.h"
#include "core/log.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/fonts.h"
#include "scripting/plugin_id.h"
#include "theme/builtin_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/scheme.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace {

  // The value at a diagnostic's dotted path, which can point inside an array. Null for a table or an unset key. Keys
  // may contain dots themselves.
  const toml::node* valueAt(const toml::table& table, std::string_view path) {
    for (const auto& [key, node] : table) {
      if (!path.starts_with(key.str())) {
        continue;
      }
      const auto rest = path.substr(key.str().size());
      if (const auto* child = node.as_table()) {
        if (rest.starts_with('.')) {
          if (const auto* found = valueAt(*child, rest.substr(1)); found != nullptr) {
            return found;
          }
        }
      } else if (rest.empty() || rest.front() == '.' || rest.front() == '[') {
        return &node;
      }
    }
    return nullptr;
  }
  constexpr Logger kLog("config");

  const BarConfig* findBarConfig(const Config& cfg, std::string_view name) {
    const auto it = std::ranges::find(cfg.bars, name, &BarConfig::name);
    return it != cfg.bars.end() ? &*it : nullptr;
  }

  const BarMonitorOverride* findBarMonitorOverride(const BarConfig& bar, std::string_view match) {
    const auto it = std::ranges::find(bar.monitorOverrides, match, &BarMonitorOverride::name);
    return it != bar.monitorOverrides.end() ? &*it : nullptr;
  }

  void replaceBarTables(toml::table& target, const toml::table& source) {
    for (const auto* const key : {"bar", "widget"}) {
      if (const auto* node = source.get(key)) {
        target.insert_or_assign(key, *node);
      } else {
        target.erase(key);
      }
    }
  }

  toml::table barTables(const toml::table& source) {
    toml::table result;
    replaceBarTables(result, source);
    return result;
  }

  bool putOverride(toml::table& root, const std::vector<std::string>& path, const ConfigOverrideValue& value) {
    if (path.empty()) {
      return false;
    }
    auto* table = &root;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
      table = pollen::desktop::config::ensureTable(*table, path[i]);
      if (!table) {
        return false;
      }
    }
    pollen::desktop::config::insertOverrideValue(*table, path.back(), value);
    return true;
  }

  bool overridePresenceIsSemantic(const std::vector<std::string>& path) {
    if (path.size() == 3 && path[0] == "widget" && path[2] == "type") {
      return true;
    }

    if (path.size() >= 6
        && path[0] == "bar"
        && path[2] == "monitor"
        && path[4] == pollen::desktop::ipc::kMonitorWidget) {
      return true;
    }

    // Saving a size shares the fonts with other apps, even at the default size (GtkThemeSync::apply).
    if (path == std::vector<std::string>{"shell", "font", pollen::desktop::ipc::fonts::size}) {
      return true;
    }

    if (path.size() != 5 || path[0] != "bar" || path[2] != "monitor") {
      return false;
    }
    const auto& key = path[4];
    return key == "match" || key == "start" || key == "center" || key == "end";
  }

} // namespace

void ConfigService::setPluginEnabled(std::string_view pluginId, bool enabled) {
  if (!scripting::isValidPluginId(pluginId)) {
    return;
  }
  if (m_overridesPath.empty()) {
    return;
  }

  const std::string id(pluginId);
  std::vector<std::string> next = m_config.plugins.enabled;
  const bool currentlyEnabled = std::ranges::contains(next, id);

  if (enabled) {
    if (currentlyEnabled) {
      return; // already enabled
    }
    next.push_back(id);
  } else {
    if (!currentlyEnabled) {
      return; // already disabled
    }
    std::erase(next, id);
  }

  toml::array enabledArray;
  for (const auto& plugin : next) {
    enabledArray.push_back(plugin);
  }
  auto* pluginsTbl = pollen::desktop::config::ensureTable(m_overridesTable, "plugins");
  pluginsTbl->insert_or_assign("enabled", std::move(enabledArray));

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }

  loadAll();
  fireReloadCallbacks();
}

void ConfigService::addPluginSource(const PluginSourceConfig& source) {
  if (m_overridesPath.empty() || !isValidPluginSourceName(source.name)) {
    return;
  }

  const auto sourceTable = [](const PluginSourceConfig& src) {
    toml::table entry;
    entry.insert_or_assign("name", src.name);
    entry.insert_or_assign("kind", std::string(enumToKey(kPluginSourceKinds, src.kind)));
    entry.insert_or_assign("location", src.location);
    if (!src.enabled) {
      entry.insert_or_assign("enabled", false);
    }
    return entry;
  };

  auto* pluginsTbl = pollen::desktop::config::ensureTable(m_overridesTable, "plugins");
  auto* arr = pluginsTbl->get_as<toml::array>("source");
  bool sourceWritten = false;
  if (arr == nullptr) {
    toml::array seededSources;
    for (const auto& existing : m_config.plugins.sources) {
      if (!isValidPluginSourceName(existing.name)) {
        continue;
      }
      seededSources.push_back(sourceTable(existing.name == source.name ? source : existing));
      sourceWritten = sourceWritten || existing.name == source.name;
    }
    auto [it, _] = pluginsTbl->insert_or_assign("source", std::move(seededSources));
    arr = it->second.as_array();
  }

  if (!sourceWritten) {
    // A source name is an identity, not a duplicate key. Replace any existing entry
    // in place: source order is precedence, so toggling enabled must not move the
    // source to the end. Append only when the name isn't present yet.
    bool replaced = false;
    for (auto it = arr->begin(); it != arr->end(); ++it) {
      const auto* tbl = it->as_table();
      const auto name = tbl != nullptr ? (*tbl)["name"].value<std::string>() : std::nullopt;
      if (name && *name == source.name) {
        arr->replace(it, sourceTable(source));
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      arr->push_back(sourceTable(source));
    }
  }

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }
  loadAll();
  fireReloadCallbacks();
}

void ConfigService::removePluginSource(std::string_view name) {
  if (m_overridesPath.empty()) {
    return;
  }
  auto* pluginsTbl = m_overridesTable.get_as<toml::table>("plugins");
  if (pluginsTbl == nullptr) {
    return;
  }
  auto* arr = pluginsTbl->get_as<toml::array>("source");
  if (arr == nullptr) {
    return;
  }

  bool removed = false;
  for (auto it = arr->begin(); it != arr->end();) {
    const auto* tbl = it->as_table();
    const auto entryName = tbl != nullptr ? (*tbl)["name"].value<std::string>() : std::nullopt;
    if (entryName && *entryName == name) {
      it = arr->erase(it);
      removed = true;
    } else {
      ++it;
    }
  }
  if (!removed) {
    return;
  }

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }
  loadAll();
  fireReloadCallbacks();
}

void ConfigService::setThemeMode(ThemeMode mode) {
  if (m_overridesPath.empty()) {
    return;
  }

  auto* themeTbl = pollen::desktop::config::ensureTable(m_overridesTable, "theme");
  themeTbl->insert_or_assign("mode", std::string(enumToKey(kThemeModes, mode)));

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }

  // Rebuild Config and fan out reload callbacks so ThemeService transitions.
  loadAll();
  fireReloadCallbacks();
}

bool ConfigService::setThemeColorScheme(PaletteSource source, std::string_view valueRaw) {
  if (m_overridesPath.empty()) {
    return false;
  }

  const std::string value = StringUtils::trim(valueRaw);
  if (value.empty()) {
    return false;
  }

  switch (source) {
  case PaletteSource::Builtin:
    if (pollen::desktop::theme::findBuiltinPalette(value) == nullptr) {
      return false;
    }
    break;
  case PaletteSource::Wallpaper:
    if (!pollen::desktop::theme::schemeFromString(value)) {
      return false;
    }
    break;
  case PaletteSource::Community:
    break;
  case PaletteSource::Custom:
    if (value.contains('/') || !std::filesystem::exists(pollen::desktop::theme::customPalettePath(value))) {
      return false;
    }
    break;
  }

  auto* themeTbl = pollen::desktop::config::ensureTable(m_overridesTable, "theme");
  themeTbl->insert_or_assign("source", std::string(enumToKey(kPaletteSources, source)));

  switch (source) {
  case PaletteSource::Builtin:
    themeTbl->insert_or_assign("builtin", value);
    break;
  case PaletteSource::Wallpaper:
    themeTbl->insert_or_assign("wallpaper_scheme", value);
    break;
  case PaletteSource::Community:
    themeTbl->insert_or_assign("community_palette", value);
    break;
  case PaletteSource::Custom:
    themeTbl->insert_or_assign("custom_palette", value);
    break;
  }

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return false;
  }

  loadAll();
  fireReloadCallbacks();
  return true;
}

void ConfigService::setPluginsAutoUpdate(PluginAutoUpdateMode mode) {
  if (m_overridesPath.empty()) {
    return;
  }

  auto* pluginsTbl = pollen::desktop::config::ensureTable(m_overridesTable, "plugins");
  const auto existingKey = (*pluginsTbl)["auto_update"].value<std::string>();
  const auto existingMode = existingKey.has_value() ? enumFromKey(kPluginAutoUpdateModes, *existingKey) : std::nullopt;
  if (existingMode.has_value() && *existingMode == mode && m_config.plugins.autoUpdate == mode) {
    return;
  }

  pluginsTbl->insert_or_assign("auto_update", std::string(enumToKey(kPluginAutoUpdateModes, mode)));

  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }

  loadAll();
  fireReloadCallbacks();
}

namespace {

  DesktopWidgetsConfig readDesktopWidgets(const toml::table& root) {
    namespace schema = pollen::desktop::config::schema;
    DesktopWidgetsConfig layout;
    if (const auto* section = root["desktop_widgets"].as_table()) {
      schema::Diagnostics diagnostics;
      schema::readInto(*section, layout, schema::desktopWidgetsSchema(), "desktop_widgets", diagnostics);
    }
    return layout;
  }

} // namespace

DesktopWidgetsConfig ConfigService::desktopWidgetsBase() const {
  using namespace pollen::desktop::config;
  const auto files = mergeConfigWithIncludes(m_configDir, systemConfigDirs());
  auto base = readDesktopWidgets(files.merged);
  if (files.merged.contains("desktop_widgets")) {
    restoreInvalidDesktopWidgets(base, {}, validateMergedConfig(files.merged, files.origins));
  }
  return base;
}

bool ConfigService::setDesktopWidgetsState(const DesktopWidgetsConfig& original, const DesktopWidgetsConfig& draft) {
  using namespace pollen::desktop::config;
  m_lastMutationError.clear();
  const bool desktopChanged = !desktopWidgetLayoutsEqual(original, draft);
  if (!desktopChanged && !m_barDraft) {
    return true;
  }
  if (m_overridesPath.empty()) {
    m_lastMutationError = "No desktop settings file is available.";
    return false;
  }

  // An external save may not have reached the debounced file watcher yet (desktop_widgets_config_test).
  auto files = mergeConfigWithIncludes(m_configDir, systemConfigDirs());
  if (!files.firstError.empty()) {
    m_lastMutationError = files.firstErrorOrigin.prefixedShort(m_configDir, files.firstError);
    return false;
  }
  toml::table latest;
  std::error_code error;
  if (std::filesystem::exists(m_overridesPath, error)) {
    try {
      latest = toml::parse_file(m_overridesPath);
    } catch (const toml::parse_error& e) {
      m_lastMutationError = parseErrorOrigin(e, m_overridesPath).prefixedShort(m_configDir, e.description());
      return false;
    }
  } else if (error) {
    m_lastMutationError = m_overridesPath + ": " + error.message();
    return false;
  }

  // Check both layers before replacing either. Unrelated settings stay in latest (bar_config_test).
  if (m_barDraft && (barTables(files.merged) != m_barDraft->files || barTables(latest) != m_barDraft->original)) {
    m_lastMutationError = "The bar layout changed outside the editor. Cancel your changes and reopen Edit Mode.";
    return false;
  }
  const auto base = readDesktopWidgets(files.merged);
  files.origins.record(m_overridesPath, latest);
  mergeSettings(files.merged, latest);
  const auto baseline = validateMergedConfig(files.merged, files.origins);
  if (m_barDraft) {
    replaceBarTables(latest, m_barDraft->overrides);
  }
  if (!desktopChanged) {
    return commitOverrideTable(std::move(latest), nullptr, {.baseline = &baseline});
  }
  auto current = readDesktopWidgets(files.merged);
  restoreInvalidDesktopWidgets(current, m_config.desktopWidgets, baseline);
  if (!desktopWidgetLayoutsEqual(current, original)) {
    m_lastMutationError = "The desktop widget layout changed outside the editor. Discard your edits and reopen it.";
    return false;
  }

  for (const auto& [name, fileProfile] : base.profiles) {
    const auto profile = draft.profiles.find(name);
    if (profile == draft.profiles.end()) {
      m_lastMutationError = "Cannot remove desktop widget profile: " + name;
      return false;
    }
    for (const auto& widget : fileProfile.widgets) {
      if (!std::ranges::contains(profile->second.widgets, widget.id, &DesktopWidgetState::id)
          && original.profiles.contains(name)
          && std::ranges::contains(original.profiles.at(name).widgets, widget.id, &DesktopWidgetState::id)) {
        m_lastMutationError = "Cannot remove a file-defined desktop widget: " + widget.id;
        return false;
      }
    }
  }
  applyDesktopWidgetEdits(latest, base, original, draft);
  return commitOverrideTable(std::move(latest), nullptr, {.baseline = &baseline});
}

bool ConfigService::hasOverride(const std::vector<std::string>& path) const {
  if (path.empty()) {
    return false;
  }
  return pollen::desktop::config::findOverrideNode(m_overridesTable, path) != nullptr;
}

std::size_t ConfigService::overridePreserveDepthForPath(const std::vector<std::string>& path) const {
  if (path.size() > 3 && path[0] == "desktop_widgets" && path[1] == "profile" && path[2] != "default") {
    const auto files =
        pollen::desktop::config::mergeConfigWithIncludes(m_configDir, pollen::desktop::config::systemConfigDirs());
    return files.merged["desktop_widgets"]["profile"][path[2]].is_table() ? 0 : 3;
  }
  if (path.size() > 4 && path[0] == "bar" && path[2] == "monitor" && isOverrideOnlyMonitorOverride(path[1], path[3])) {
    return 4;
  }
  if (path.size() > 4 && path[0] == "wallpaper" && path[2] == "monitor" && !path[3].empty()) {
    return 4;
  }
  if (path.size() > 2 && path[0] == "bar" && isOverrideOnlyBar(path[1])) {
    return 2;
  }
  return 0;
}

void ConfigService::reconcileGroupOverrides(toml::table& candidate) const {
  const auto* barRoot = candidate.get_as<toml::table>("bar");
  if (barRoot == nullptr) {
    return;
  }

  // Scope = the table owning a group array: a bar, or one of its monitor overrides.
  std::vector<std::vector<std::string>> scopePaths;
  for (const auto& [barName, barNode] : *barRoot) {
    const auto* barTable = barNode.as_table();
    if (barTable == nullptr) {
      continue;
    }
    const std::string name(barName.str());
    if (barTable->contains(pollen::desktop::ipc::group::groups)) {
      scopePaths.push_back({"bar", name, pollen::desktop::ipc::group::groups});
    }
    const auto* monitorRoot = barTable->get_as<toml::table>("monitor");
    if (monitorRoot == nullptr) {
      continue;
    }
    for (const auto& [match, monitorNode] : *monitorRoot) {
      const auto* monitorTable = monitorNode.as_table();
      if (monitorTable != nullptr && monitorTable->contains(pollen::desktop::ipc::group::groups)) {
        scopePaths.push_back({"bar", name, "monitor", std::string(match.str()), pollen::desktop::ipc::group::groups});
      }
    }
  }
  if (scopePaths.empty()) {
    return;
  }

  const auto files = mergedConfigFiles();
  const auto resolved = configForOverrides(files, candidate);
  const auto fileConfig = configForOverrides(files, toml::table{});
  if (!resolved.has_value() || !fileConfig.has_value()) {
    return;
  }

  for (const auto& path : scopePaths) {
    const BarConfig* bar = findBarConfig(*resolved, path[1]);
    const BarConfig* fileBar = findBarConfig(*fileConfig, path[1]);
    if (bar == nullptr || fileBar == nullptr) {
      continue;
    }

    const bool monitorScope = path.size() == 5;
    const BarMonitorOverride* ovr = monitorScope ? findBarMonitorOverride(*bar, path[3]) : nullptr;
    if (monitorScope && (ovr == nullptr || !ovr->groups.has_value())) {
      continue;
    }
    const BarMonitorOverride* fileOvr = monitorScope ? findBarMonitorOverride(*fileBar, path[3]) : nullptr;

    const std::vector<BarGroup>& current = monitorScope ? *ovr->groups : bar->groups;
    const std::vector<BarGroup>& base =
        fileOvr != nullptr && fileOvr->groups.has_value() ? *fileOvr->groups : fileBar->groups;
    const std::set<std::string> referenced =
        monitorScope ? groupRefsForMonitorScope(*bar, *ovr) : groupRefsForBarScope(*bar);

    const std::vector<BarGroup> reconciled = reconcileGroups(current, base, referenced);
    if (reconciled == current) {
      continue;
    }
    if (reconciled == base) {
      pollen::desktop::config::eraseOverridePath(candidate, path, overridePreserveDepthForPath(path));
      continue;
    }
    toml::table* scopeTable = &candidate;
    for (std::size_t i = 0; i + 1 < path.size() && scopeTable != nullptr; ++i) {
      scopeTable = scopeTable->get_as<toml::table>(path[i]);
    }
    if (scopeTable != nullptr) {
      pollen::desktop::config::insertOverrideValue(*scopeTable, pollen::desktop::ipc::group::groups, reconciled);
    }
  }
}

toml::table ConfigService::mergedConfigFiles() const {
  auto files =
      pollen::desktop::config::mergeConfigWithIncludes(m_configDir, pollen::desktop::config::systemConfigDirs());
  if (!files.firstError.empty()) {
    kLog.warn(
        "skipping config error in effective override comparison: {}", files.firstErrorOrigin.prefixed(files.firstError)
    );
  }
  return std::move(files.merged);
}

std::optional<Config> ConfigService::configForOverrides(const toml::table& files, const toml::table& overrides) const {
  Config parsed;
  toml::table merged = files;
  pollen::desktop::config::mergeSettings(merged, overrides);

  try {
    pollen::desktop::config::parseConfigTable(merged, parsed, false, false);
  } catch (const std::exception& e) {
    kLog.warn("effective override comparison parse failed: {}", e.what());
    return std::nullopt;
  }
  return parsed;
}

pollen::desktop::config::schema::Diagnostics
ConfigService::diagnosticsForOverrides(const toml::table& overrides) const {
  auto mergeResult =
      pollen::desktop::config::mergeConfigWithIncludes(m_configDir, pollen::desktop::config::systemConfigDirs());
  toml::table merged = std::move(mergeResult.merged);
  pollen::desktop::config::ConfigOriginIndex origins = std::move(mergeResult.origins);
  pollen::desktop::config::schema::Diagnostics diagnostics;
  if (!mergeResult.firstError.empty()) {
    diagnostics.fatalAt(std::move(mergeResult.firstErrorOrigin), "syntax", mergeResult.firstError, "config.syntax");
  }

  if (!m_overridesPath.empty()) {
    origins.record(std::filesystem::path(m_overridesPath), overrides);
  }
  pollen::desktop::config::mergeSettings(merged, overrides);
  origins.annotate(diagnostics);

  auto semantic = pollen::desktop::config::validateMergedConfig(merged, origins);
  diagnostics.entries.insert(
      diagnostics.entries.end(), std::make_move_iterator(semantic.entries.begin()),
      std::make_move_iterator(semantic.entries.end())
  );
  return diagnostics;
}

pollen::desktop::config::schema::Diagnostics ConfigService::existingDiagnostics(const toml::table& candidate) const {
  auto existing = diagnosticsForOverrides(m_persistedOverridesTable);
  // An override can hide a problem in the files. It is not a new one when a change uncovers it.
  auto files = diagnosticsForOverrides({});
  std::ranges::move(files.entries, std::back_inserter(existing.entries));
  // Writing a bad value is always to blame, even one that equals a bad value already there.
  std::erase_if(existing.entries, [&](const auto& entry) {
    const auto* written = valueAt(candidate, entry.path);
    const auto* saved = valueAt(m_persistedOverridesTable, entry.path);
    return written != nullptr
        && (saved == nullptr
            || pollen::desktop::config::tomlNodeToJson(*written) != pollen::desktop::config::tomlNodeToJson(*saved));
  });
  return existing;
}

bool ConfigService::validateOverrideMutation(const toml::table& candidateOverrides, const OverrideDiagnostics& known) {
  using pollen::desktop::config::schema::Diagnostics;
  m_lastMutationError.clear();
  if (!m_overridesParseError.empty()) {
    m_lastMutationError = m_overridesParseError.flatten(m_configDir);
    return false;
  }

  try {
    std::optional<Diagnostics> computedCandidate;
    if (known.candidate == nullptr) {
      computedCandidate = diagnosticsForOverrides(candidateOverrides);
    }
    const Diagnostics& candidate = known.candidate != nullptr ? *known.candidate : *computedCandidate;
    const auto fatal = std::ranges::find_if(candidate.entries, [](const auto& entry) {
      return entry.severity == Diagnostics::Severity::Error
          && entry.recoveryScope == Diagnostics::RecoveryScope::Document;
    });
    if (fatal != candidate.entries.end()) {
      m_lastMutationError = fatal->describeShort(m_configDir);
      return false;
    }
    std::optional<Diagnostics> computedBaseline;
    if (known.baseline == nullptr) {
      computedBaseline = existingDiagnostics(candidateOverrides);
    }
    const Diagnostics& baseline = known.baseline != nullptr ? *known.baseline : *computedBaseline;
    const auto introduced = candidate.introducedErrorsComparedTo(baseline);
    if (!introduced.entries.empty()) {
      const auto& entry = introduced.entries.front();
      m_lastMutationError = entry.describeShort(m_configDir);
      return false;
    }
  } catch (const std::exception& e) {
    m_lastMutationError = e.what();
    return false;
  }
  return true;
}

bool ConfigService::overridePathEffectiveInTable(
    const std::vector<std::string>& path, const toml::table& overrides, const toml::table& files,
    const Config& parsedWith
) const {
  if (path.empty() || pollen::desktop::config::findOverrideNode(overrides, path) == nullptr) {
    return false;
  }

  toml::table withoutTable = overrides;
  pollen::desktop::config::eraseOverridePath(withoutTable, path, overridePreserveDepthForPath(path));
  auto withoutOverride = configForOverrides(files, withoutTable);
  if (!withoutOverride.has_value()) {
    return true;
  }

  if (const auto key = pollen::desktop::config::widgetSettingOverrideKey(path)) {
    return settings::widgetSettingOverrideIsEffective(path[1], *key, parsedWith, *withoutOverride);
  }

  if (pollen::desktop::config::isPluginSettingOverridePath(path)) {
    return settings::pluginSettingOverrideIsEffective(path[1], path[2], parsedWith, *withoutOverride);
  }

  return !pollen::desktop::config::configEqual(parsedWith, *withoutOverride);
}

bool ConfigService::eraseOverride(toml::table& table, const std::vector<std::string>& path) const {
  const bool erased = pollen::desktop::config::eraseOverridePath(table, path, overridePreserveDepthForPath(path));
  if (erased && path.size() == 2 && path[0] == "idle" && path[1] == "behavior") {
    pollen::desktop::config::eraseOverridePath(table, {"idle", "behavior_order"}, overridePreserveDepthForPath(path));
  }
  return erased;
}

// An override that matches the configuration without it carries no information; drop it so the file only
// holds real deviations and Settings offers a reset only when there is something to reset.
void ConfigService::dropRedundantOverrides(toml::table& next, std::span<const std::vector<std::string>> paths) const {
  const auto files = mergedConfigFiles();
  const auto parsed = configForOverrides(files, next);
  if (!parsed) {
    return;
  }
  for (const auto& path : paths) {
    if (!overridePresenceIsSemantic(path) && !overridePathEffectiveInTable(path, next, files, *parsed)) {
      eraseOverride(next, path);
    }
  }
}

bool ConfigService::isOverrideOnlyCalendarAccount(std::string_view id) const {
  const std::string name(id);
  return !m_configFileCalendarAccountNames.contains(name) && hasOverride({"calendar", "account", name});
}

bool ConfigService::isOverrideOnlyBar(std::string_view name) const {
  if (name.empty() || !hasOverride({"bar", std::string(name)})) {
    return false;
  }
  if (m_configFileBarNames.empty()) {
    return !pollen::desktop::config::defaultBars().contains(name);
  }
  return !m_configFileBarNames.contains(std::string(name));
}

bool ConfigService::isOverrideOnlyMonitorOverride(std::string_view barName, std::string_view match) const {
  if (barName.empty() || match.empty() || !hasOverride({"bar", std::string(barName), "monitor", std::string(match)})) {
    return false;
  }

  const auto barIt = m_configFileMonitorOverrideNames.find(std::string(barName));
  if (barIt == m_configFileMonitorOverrideNames.end()) {
    return true;
  }
  return !barIt->second.contains(std::string(match));
}

bool ConfigService::setOverride(const std::vector<std::string>& path, ConfigOverrideValue value) {
  return setOverride(path, std::move(value), nullptr);
}

bool ConfigService::validateOverride(
    const std::vector<std::string>& path, const ConfigOverrideValue& value, std::string* error
) {
  if (path.empty()) {
    if (error != nullptr) {
      *error = "invalid empty setting path";
    }
    return false;
  }

  toml::table candidate = m_overridesTable;
  toml::table* table = &candidate;
  for (std::size_t i = 0; i + 1 < path.size(); ++i) {
    table = pollen::desktop::config::ensureTable(*table, path[i]);
    if (table == nullptr) {
      if (error != nullptr) {
        *error = "setting path conflicts with a non-table value";
      }
      return false;
    }
  }
  pollen::desktop::config::insertOverrideValue(*table, path.back(), value);
  const auto candidateDiagnostics = diagnosticsForOverrides(candidate);
  const std::string settingPath = pollen::desktop::config::overridePathKey(path);
  const auto fieldError = std::ranges::find_if(candidateDiagnostics.entries, [&](const auto& entry) {
    return entry.severity == pollen::desktop::config::schema::Diagnostics::Severity::Error && entry.path == settingPath;
  });
  if (fieldError != candidateDiagnostics.entries.end()) {
    m_lastMutationError = fieldError->describeShort(m_configDir);
    if (error != nullptr) {
      *error = m_lastMutationError;
    }
    return false;
  }

  const bool valid = validateOverrideMutation(candidate, {.candidate = &candidateDiagnostics});
  if (!valid && error != nullptr) {
    *error = m_lastMutationError;
  }
  return valid;
}

bool ConfigService::setOverride(const std::vector<std::string>& path, ConfigOverrideValue value, bool* changed) {
  std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> overrides;
  overrides.emplace_back(path, std::move(value));
  return setOverrides(overrides, changed);
}

bool ConfigService::setOverrides(
    const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides
) {
  return setOverrides(overrides, nullptr);
}

bool ConfigService::setOverrides(
    const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides, bool* changed
) {
  if (changed != nullptr) {
    *changed = false;
  }
  if (m_overridesPath.empty() || overrides.empty()) {
    return false;
  }
  return mutateOverrides(overrides, {}, changed);
}

bool ConfigService::clearBarPreview() {
  if (!m_barDraft) {
    return false;
  }
  const bool changed = m_barDraft->preview.bars != m_config.bars || m_barDraft->preview.widgets != m_config.widgets;
  m_barDraft.reset();
  return changed;
}

bool ConfigService::stageBarEdits(
    const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& changes, const std::string& removed
) {
  using namespace pollen::desktop::config;
  m_lastMutationError.clear();
  toml::table initial;
  if (!m_barDraft) {
    const auto files = mergeConfigWithIncludes(m_configDir, systemConfigDirs());
    if (!files.firstError.empty()) {
      m_lastMutationError = files.firstErrorOrigin.prefixedShort(m_configDir, files.firstError);
      return false;
    }
    initial = barTables(files.merged);
  }
  auto next = m_barDraft ? m_barDraft->overrides : barTables(m_overridesTable);
  for (const auto& [path, value] : changes) {
    if (!putOverride(next, path, value)) {
      m_lastMutationError = "Cannot update the bar layout.";
      return false;
    }
  }
  const auto& source = m_barDraft ? m_barDraft->files : initial;
  auto edited = configForOverrides(source, next);
  if (!edited) {
    m_lastMutationError = "Cannot preview the bar layout.";
    return false;
  }
  for (const auto& path : changes | std::views::keys) {
    if (!overridePresenceIsSemantic(path) && !overridePathEffectiveInTable(path, next, source, *edited)) {
      eraseOverride(next, path);
    }
  }
  if (!removed.empty()) {
    retireBarEntry(next, source, *edited, changes.front().first[1], removed);
    edited = configForOverrides(source, next);
    if (!edited) {
      m_lastMutationError = "Cannot preview the bar layout.";
      return false;
    }
  }
  if (!m_barDraft) {
    m_barDraft = std::make_unique<BarDraft>();
    m_barDraft->files = std::move(initial);
    m_barDraft->original = barTables(m_overridesTable);
  }
  if (next == m_barDraft->original) {
    m_barDraft.reset();
  } else {
    m_barDraft->overrides = std::move(next);
    m_barDraft->preview = std::move(*edited);
  }
  return true;
}

void ConfigService::retireBarEntry(
    toml::table& next, const toml::table& files, Config& edited, const std::string& barName, const std::string& entry
) {
  using namespace pollen::desktop::config;
  namespace ipc = pollen::desktop::ipc;
  const auto base = configForOverrides(files, {});
  if (!base) {
    return;
  }

  const auto retire = [&](const std::string& name) {
    const auto type = next["widget"][name]["type"].value<std::string_view>();
    if (!type
        || name.contains('.')
        || !ipc::barWidgetSuffix(name, *type)
        || files["widget"][name]
        || barReferencesWidget(*base, name)
        || barReferencesWidget(edited, name)) {
      return;
    }
    eraseOverride(next, {"widget", name});
    for (const auto& bar : edited.bars) {
      for (const auto& monitor : bar.monitorOverrides) {
        if (monitor.widgets.contains(name)) {
          eraseOverride(next, {"bar", bar.name, "monitor", monitor.name, ipc::kMonitorWidget, name});
        }
      }
    }
  };
  if (isGroupToken(entry)) {
    const auto bar = std::ranges::find(edited.bars, barName, &BarConfig::name);
    if (bar != edited.bars.end()) {
      const auto members = retireBarGroup(next, *bar, findBarConfig(*base, barName), groupTokenId(entry));
      for (const auto& member : members) {
        retire(member);
      }
      if (!members.empty()) {
        std::vector<std::vector<std::string>> paths{{"bar", barName, ipc::group::groups}};
        for (const auto& monitor : bar->monitorOverrides) {
          if (monitor.groups) {
            paths.push_back({"bar", barName, "monitor", monitor.name, ipc::group::groups});
          }
        }
        dropRedundantOverrides(next, paths);
      }
    }
  } else {
    retire(entry);
  }
}

bool ConfigService::mutateOverrides(
    const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides,
    const std::vector<std::vector<std::string>>& clearPaths, bool* changed
) {
  if (changed != nullptr) {
    *changed = false;
  }
  if (m_overridesPath.empty()) {
    return false;
  }

  toml::table next = m_overridesTable;

  bool anyCleared = false;
  for (const auto& path : clearPaths) {
    if (path.empty()) {
      return false;
    }
    anyCleared = eraseOverride(next, path) || anyCleared;
  }

  for (const auto& [path, value] : overrides) {
    if (!putOverride(next, path, value)) {
      return false;
    }
  }

  if (!overrides.empty()) {
    std::vector<std::vector<std::string>> paths;
    paths.reserve(overrides.size());
    std::ranges::copy(overrides | std::views::keys, std::back_inserter(paths));
    dropRedundantOverrides(next, paths);
  }

  if (overrides.empty() && !anyCleared) {
    m_lastMutationError.clear();
    return true;
  }

  if (anyCleared) {
    reconcileGroupOverrides(next);
  }

  return commitOverrideTable(std::move(next), changed);
}

bool ConfigService::commitOverrideTable(toml::table next, bool* changed, const OverrideDiagnostics& known) {
  if (next == m_overridesTable) {
    m_lastMutationError.clear();
    return true;
  }

  // writeOverridesToFile validates the new table and restores the persisted one on failure.
  m_overridesTable = std::move(next);
  if (!writeOverridesToFile(known)) {
    if (m_lastMutationError.empty()) {
      kLog.warn("failed to write {}", m_overridesPath);
    }
    return false;
  }

  if (changed != nullptr) {
    *changed = true;
  }
  loadAll();
  fireReloadCallbacks();
  return true;
}

bool ConfigService::clearOverride(const std::vector<std::string>& path) {
  bool changed = false;
  if (!clearOverrides({path}, &changed)) {
    return false;
  }
  return changed;
}

bool ConfigService::clearOverrides(const std::vector<std::vector<std::string>>& paths, bool* changed) {
  return mutateOverrides({}, paths, changed);
}

void ConfigService::setWallpaperChangeCallback(ChangeCallback callback) {
  m_wallpaperChangeCallback = std::move(callback);
}

void ConfigService::notifyWallpaperChange() {
  if (m_wallpaperBatchDepth > 0) {
    m_wallpaperBatchDirty = true;
    return;
  }
  if (m_wallpaperChangeCallback) {
    m_wallpaperChangeCallback();
  }
}

void ConfigService::setWallpaperPath(
    const std::optional<std::string>& connectorName, const std::string& path,
    const std::vector<std::string>& allConnectors
) {
  if (m_overridesPath.empty() || (connectorName.has_value() && connectorName->empty())) {
    return;
  }
  if (!m_wallpaperState.writePathToTable(m_overridesTable, connectorName, path, allConnectors)) {
    return;
  }
  if (!writeOverridesToFile()) {
    kLog.warn("failed to write {}", m_overridesPath);
    return;
  }
  m_wallpaperState.applyPath(connectorName, path, allConnectors);
  notifyWallpaperChange();
}

bool ConfigService::writeOverridesToFile(const OverrideDiagnostics& known) {
  if (m_overridesPath.empty()) {
    m_overridesTable = m_persistedOverridesTable;
    return false;
  }
  if (!validateOverrideMutation(m_overridesTable, known)) {
    m_overridesTable = m_persistedOverridesTable;
    return false;
  }
  const auto& output = m_overridesTable;

  std::ostringstream out;
  out << toml::toml_formatter{output, toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings};
  if (!out.good()) {
    m_lastMutationError = "Failed to serialize desktop settings.";
    m_overridesTable = m_persistedOverridesTable;
    return false;
  }
  std::string text = out.str();
  // Subscription URLs can grant access to the calendar.
  const auto mode = output["calendar"]["account"] ? std::optional{FileUtils::privateFileMode()} : std::nullopt;
  if (!writeTextFileAtomic(m_overridesPath, text, mode)) {
    m_lastMutationError = "Failed to write " + m_overridesPath;
    m_overridesTable = m_persistedOverridesTable;
    return false;
  }
  m_lastWrittenOverridesText = std::move(text);
  m_persistedOverridesTable = m_overridesTable;
  return true;
}
