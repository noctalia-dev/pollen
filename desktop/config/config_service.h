#pragma once

#include "config/config_types.h"
#include "config/config_watcher.h"
#include "config/schema/diagnostics.h"
#include "config/state_store.h"
#include "config/toml.h"
#include "config/wallpaper_state.h"
#include "core/timer_manager.h"
#include "render/text/font_family.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class IpcService;
class UPowerService;
class NotificationManager;

// Diagnostics a caller already computed for an override mutation, so validation does not merge
// and validate the same tables again. Null members are computed on demand.
struct OverrideDiagnostics {
  const pollen::desktop::config::schema::Diagnostics* baseline = nullptr;  // for the persisted overrides
  const pollen::desktop::config::schema::Diagnostics* candidate = nullptr; // for the candidate table
};

class ConfigService {
public:
  using ReloadCallback = std::function<void()>;
  using ChangeCallback = std::function<void()>;

  // RAII scope that coalesces wallpaper changes: any setWallpaperPath() calls
  // inside the scope skip the per-call callback, and a single callback is
  // fired on scope exit if anything actually changed.
  class WallpaperBatch {
  public:
    explicit WallpaperBatch(ConfigService& config);
    ~WallpaperBatch();
    WallpaperBatch(const WallpaperBatch&) = delete;
    WallpaperBatch& operator=(const WallpaperBatch&) = delete;

  private:
    ConfigService& m_config;
  };

  ConfigService();
  ~ConfigService() = default;

  ConfigService(const ConfigService&) = delete;
  ConfigService& operator=(const ConfigService&) = delete;

  const Config& config() const noexcept { return m_config; }
  const std::string& iconTheme() const noexcept {
    return m_config.shell.iconTheme.empty() ? m_systemIconTheme : m_config.shell.iconTheme;
  }
  bool refreshInterfaceSettings();
  text::FontFamilies fontFamilies() const;
  std::shared_ptr<const toml::table> configTable() const noexcept { return m_configTable; }
  bool shouldLockBeforeSuspend() const noexcept { return m_config.lockscreen.lockBeforeSuspend; }
  // Which sections changed in the reload currently being dispatched. Valid while
  // reload callbacks run; subscribers consult it to skip unaffected work.
  const ConfigChangeSet& lastChange() const noexcept { return m_lastChange; }
  const std::string& lastMutationError() const noexcept { return m_lastMutationError; }
  bool matchesKeybind(KeybindAction action, std::uint32_t sym, std::uint32_t modifiers) const;
  int watchFd() const noexcept { return m_watcher.fd(); }
  std::optional<bool> stateBool(std::string_view owner, std::string_view key) const;
  bool stateOwnerValid(std::string_view owner) const;
  bool stateContains(std::string_view owner, std::string_view key) const;
  const std::string& stateParseError() const noexcept { return m_stateStore.parseError(); }
  std::optional<std::vector<std::string>> stateStringArray(std::string_view owner, std::string_view key) const;
  bool setStateStringArray(std::string_view owner, std::string_view key, const std::vector<std::string>& value);
  std::optional<std::string> stateString(std::string_view owner, std::string_view key) const;

  // The optional label names the subscriber; nothing reads it since reload profiling was not ported.
  void addReloadCallback(ReloadCallback callback, std::string_view label = {});
  void setNotificationManager(NotificationManager* manager);
  void checkReload();
  void forceReload();

  void registerIpc(IpcService& ipc, const UPowerService* upower = nullptr);
  nlohmann::json configDumpJson(const UPowerService* upower = nullptr) const;
  std::expected<nlohmann::json, std::string>
  applyOverridesJson(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll);

  // App-managed wallpaper paths in the desktop overrides.
  const pollen::desktop::config::WallpaperState& wallpaper() const noexcept { return m_wallpaperState; }
  void setWallpaperPath(
      const std::optional<std::string>& connectorName, const std::string& path,
      const std::vector<std::string>& allConnectors = {}
  );
  void setWallpaperChangeCallback(ChangeCallback callback);

  // Add/remove a plugin id ("author/plugin") from the effective [plugins].enabled
  // list. Persists the resulting override list to settings.toml and triggers the
  // reload pipeline. No-op if already in that state.
  void setPluginEnabled(std::string_view pluginId, bool enabled);

  // Add (replacing any same-named entry) or remove a plugin source in
  // [[plugins.source]], then trigger the reload pipeline.
  void addPluginSource(const PluginSourceConfig& source);
  void removePluginSource(std::string_view name);

  // Persist the global [plugins].auto_update mode to settings.toml and trigger the
  // reload pipeline. Drives background auto-update of git sources per mode.
  void setPluginsAutoUpdate(PluginAutoUpdateMode mode);

  // Persist a theme-mode override to settings.toml and trigger the reload pipeline.
  void setThemeMode(ThemeMode mode);
  // Persist `[theme].source` and the palette field for that source, then reload.
  [[nodiscard]] bool setThemeColorScheme(PaletteSource source, std::string_view value);
  // File-defined widgets can be reset or hidden, not removed by the editor.
  DesktopWidgetsConfig desktopWidgetsBase() const;
  bool setDesktopWidgetsState(
      const DesktopWidgetsConfig& original, const DesktopWidgetsConfig& draft, const HomeLayoutEdits* home = nullptr
  );
  const Config& barPreview() const { return m_barDraft ? m_barDraft->preview : m_config; }
  bool clearBarPreview();
  [[nodiscard]] bool stageBarEdits(
      const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& changes,
      const std::string& removed = {}
  );
  // Persist app-owned UI/runtime state to state.toml. This does not affect Config reloads.
  bool setStateBool(std::string_view owner, std::string_view key, bool value);
  bool setStateString(std::string_view owner, std::string_view key, std::string_view value);
  bool clearStateOwner(std::string_view owner);
  bool hasOverride(const std::vector<std::string>& path) const;
  bool isOverrideOnlyCalendarAccount(std::string_view id) const;
  bool isOverrideOnlyBar(std::string_view name) const;
  bool isOverrideOnlyMonitorOverride(std::string_view barName, std::string_view match) const;
  bool setOverride(const std::vector<std::string>& path, ConfigOverrideValue value);
  bool setOverride(const std::vector<std::string>& path, ConfigOverrideValue value, bool* changed);
  bool validateOverride(
      const std::vector<std::string>& path, const ConfigOverrideValue& value, std::string* error = nullptr
  );
  bool setOverrides(const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides);
  bool
  setOverrides(const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides, bool* changed);
  // Sets and clears in one commit. Callers that both write new keys and retire keys the new shape no
  // longer owns must use this: two separate commits publish an intermediate config that fails schema
  // validation and raises a config-error notification.
  bool mutateOverrides(
      const std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>& overrides,
      const std::vector<std::vector<std::string>>& clearPaths, bool* changed
  );
  bool clearOverride(const std::vector<std::string>& path);
  bool clearOverrides(const std::vector<std::vector<std::string>>& paths, bool* changed);

private:
  void loadAll();
  void applyPendingWatchReload();
  static Config makeDefaultConfig();
  toml::table mergedConfigFiles() const;
  std::optional<Config> configForOverrides(const toml::table& files, const toml::table& overrides) const;
  pollen::desktop::config::schema::Diagnostics diagnosticsForOverrides(const toml::table& overrides) const;
  // Problems that replacing the saved overrides with `candidate` is not to blame for.
  pollen::desktop::config::schema::Diagnostics existingDiagnostics(const toml::table& candidate) const;
  // Rejects a candidate that adds errors compared to the persisted overrides.
  bool validateOverrideMutation(const toml::table& candidateOverrides, const OverrideDiagnostics& known = {});
  // `parsedWith` is the configuration with every entry of `overrides` applied.
  bool overridePathEffectiveInTable(
      const std::vector<std::string>& path, const toml::table& overrides, const toml::table& files,
      const Config& parsedWith
  ) const;
  bool eraseOverride(toml::table& table, const std::vector<std::string>& path) const;
  void dropRedundantOverrides(toml::table& next, std::span<const std::vector<std::string>> paths) const;
  std::size_t overridePreserveDepthForPath(const std::vector<std::string>& path) const;
  // A group override replaces the whole array, so clearing a lane override can restore a
  // config-file lane whose group token the override no longer defines. Rewrites the affected
  // arrays in `candidate` so every referenced group resolves again.
  void reconcileGroupOverrides(toml::table& candidate) const;
  // Validates `next`, persists it, and reloads. `changed` reports whether anything moved.
  bool commitOverrideTable(toml::table next, bool* changed, const OverrideDiagnostics& known = {});
  std::expected<void, std::string>
  applyIpcOverrides(toml::table candidateOverrides, std::span<const std::vector<std::string>> setPaths);
  void fireReloadCallbacks();
  void loadOverridesFromFile();
  // A config problem kept as location + text rather than one pre-joined string:
  // the on-screen notification puts the location in its title and the text in
  // its body. `message` is "<dotted.path>: <problem>" and never carries a location.
  struct ConfigProblem {
    pollen::desktop::config::schema::SourceOrigin origin;
    std::string message;

    bool empty() const { return message.empty(); }
    // Single-line form for logs and the settings status banner.
    std::string flatten(std::string_view baseDir) const { return origin.prefixedShort(baseDir, message); }
    static ConfigProblem from(const pollen::desktop::config::schema::Diagnostics::Entry& entry) {
      return ConfigProblem{entry.origin, entry.path + ": " + entry.message};
    }
  };

  void setConfigParseError(ConfigProblem problem);
  // Validates m_overridesTable against the persisted table and writes it; restores the persisted
  // table on failure.
  bool writeOverridesToFile(const OverrideDiagnostics& known = {});
  void notifyWallpaperChange();

  struct BarDraft {
    toml::table files;
    toml::table original;
    toml::table overrides;
    Config preview;
  };
  std::unique_ptr<BarDraft> m_barDraft;
  void retireBarEntry(
      toml::table& next, const toml::table& files, Config& edited, const std::string& barName, const std::string& entry
  );
  Config m_config;
  std::string m_systemIconTheme;
  text::FontFamilies m_systemFonts;
  ConfigChangeSet m_lastChange;

  std::shared_ptr<const toml::table> m_configTable;

  // Hand-authored config directory: all *.toml merged alphabetically.
  std::string m_configDir;

  // App-writable settings file (state dir): lives outside config dir so it
  // can still be written when the config dir is read-only (e.g. NixOS).
  std::string m_overridesPath;
  // App-owned UI/runtime state. This is not a config layer and is never
  // deep-merged into Config.
  StateStore m_stateStore;
  toml::table m_overridesTable;
  toml::table m_persistedOverridesTable;
  std::unordered_set<std::string> m_configFileCalendarAccountNames;
  std::unordered_set<std::string> m_configFileBarNames;
  std::unordered_map<std::string, std::unordered_set<std::string>> m_configFileMonitorOverrideNames;
  pollen::desktop::config::WallpaperState m_wallpaperState;

  ConfigProblem m_overridesParseError;
  ConfigProblem m_pendingError;             // parse error from initial load, notified once the manager is wired up
  uint32_t m_configErrorNotificationId = 0; // ID of the active config-error notification, 0 if none
  NotificationManager* m_notificationManager = nullptr;

  pollen::desktop::config::ConfigWatcher m_watcher;
  // Watch events are coalesced into one reload after a short quiet period.
  Timer m_watchReloadTimer;
  bool m_pendingConfigReload = false;
  bool m_pendingOverridesReload = false;
  // Set by the last loadAll(): every file pulled in (root + included) and every
  // directory named in an [include].files list. Drives the watcher's include watches.
  std::vector<std::filesystem::path> m_includeLoadedFiles;
  std::vector<std::filesystem::path> m_includeDirs;

  // Exact text of the shell's last overrides write, to tell its own watch echo from external edits.
  std::optional<std::string> m_lastWrittenOverridesText;
  std::string m_lastMutationError;
  int m_wallpaperBatchDepth = 0;
  bool m_wallpaperBatchDirty = false;

  ChangeCallback m_wallpaperChangeCallback;
  struct ReloadSubscriber {
    ReloadCallback callback;
    std::string label;
  };
  std::vector<ReloadSubscriber> m_reloadCallbacks;
};
