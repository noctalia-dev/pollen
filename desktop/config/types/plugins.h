#pragma once

#include "config/types/enum_option.h"
#include "config/widget_setting_value.h"
#include "pollen-desktop-ipc/community_plugins.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class PluginSourceKind : std::uint8_t {
  Git = 0,
  Path = 1,
};

constexpr EnumOption<PluginSourceKind> kPluginSourceKinds[] = {
    {PluginSourceKind::Git, pollen::desktop::ipc::community::kSourceGit, "settings.options.plugins.source.git"},
    {PluginSourceKind::Path, pollen::desktop::ipc::community::kSourcePath, "settings.options.plugins.source.path"},
};

// Background auto-update scope for git plugin sources.
enum class PluginAutoUpdateMode : std::uint8_t {
  None = 0,     // never auto-update
  Official = 1, // only the built-in "official" source
  All = 2,      // every enabled git source
};

constexpr EnumOption<PluginAutoUpdateMode> kPluginAutoUpdateModes[] = {
    {PluginAutoUpdateMode::All, "all", "settings.options.plugins.auto-update.all"},
    {PluginAutoUpdateMode::Official, "official", "settings.options.plugins.auto-update.official"},
    {PluginAutoUpdateMode::None, "none", "settings.options.plugins.auto-update.none"},
};

struct PluginSourceConfig {
  PluginSourceKind kind = PluginSourceKind::Git;
  std::string name;     // stable handle (also the clone subdir for git sources)
  std::string location; // git URL or local path
  bool enabled = true;  // disabled sources are not scanned; their clone is kept
  bool operator==(const PluginSourceConfig&) const = default;
};

// Distribution config: where plugins come from and which are turned on. User
// intent → config (declarative-friendly); clones live under the state dir.
struct PluginsConfig {
  std::vector<PluginSourceConfig> sources;
  std::vector<std::string> enabled; // active plugin ids ("author/plugin"); opt-in for every source
  PluginAutoUpdateMode autoUpdate = PluginAutoUpdateMode::All; // background auto-update scope (startup + every 6h)
  // Plugin-level setting overrides, keyed by plugin id then setting key. Seeded
  // into every entry runtime of the plugin (widget/control/service). Open-ended
  // (validated against the manifest schema), so compared via configEqual rather
  // than the defaulted operator== (which lacks int/double coercion).
  std::unordered_map<std::string, std::unordered_map<std::string, WidgetSettingValue>> pluginSettings;
  bool operator==(const PluginsConfig&) const = default;
};

// Default source seeded when [plugins] declares no [[plugins.source]]: the
// official plugin repo.
std::vector<PluginSourceConfig> defaultPluginSources();
bool isDefaultPluginSourceName(std::string_view name);
// Whether the background auto-update mode covers `source` (kind, enabled state, and
// official identity for PluginAutoUpdateMode::Official). The official source matches
// by name AND location, so a user-added source that reuses the name is not the
// official source. Pure, so the auto-update tick and its tests share one decision.
bool sourceInAutoUpdateScope(const PluginSourceConfig& source, PluginAutoUpdateMode mode);
// Source names are stable user-facing handles and git source storage directory names.
// Keep them flat so they can never escape the plugin source cache.
bool isValidPluginSourceName(std::string_view name);
