#pragma once

#include "config/config_types.h"
#include "pollen-desktop-ipc/community_plugins.h"
#include "scripting/plugin_catalog.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

class ConfigService;

namespace scripting {

  class PluginRegistry;

  // Resolve the [plugins] config into registry source roots + an enabled gate and
  // (re)scan. Pure disk work — never exports git files (no network). Shared by
  // PluginManager::refresh and the config-validate CLI so both resolve plugin
  // widget types against the same active set.
  void applyPluginSourcesToRegistry(PluginRegistry& registry, const PluginsConfig& plugins);

  struct [[nodiscard]] EnableResult {
    bool ok = false;
    std::string error;
  };

  // Owns the plugin distribution lifecycle: resolves the configured sources into
  // registry source roots + an enabled gate, and drives enable/disable. The
  // implicit local dev source (the user data dir) is always scanned. All plugins
  // are gated by [plugins].enabled. Construct one as an Application
  // member and subscribe refresh() as an early config-reload callback so the
  // registry updates before bar / control-center rebuilds.
  class PluginManager {
  public:
    explicit PluginManager(ConfigService& config) : m_config(config) {}

    // Called after an out-of-band registry change: a git `update()`, or a manifest edit
    // found during a config reload where the plugins config hasn't changed. Lets
    // Application rebuild the bar and reconcile services. Enable/disable already
    // propagate via the config-reload path, so they don't use this.
    void setOnChanged(std::function<void()> onChanged) { m_onChanged = std::move(onChanged); }

    // Called when a plugin starts or finishes its background git export (the in-flight
    // set queried by isEnabling() changed). Lets the settings UI redraw the row spinner.
    void setOnEnablingChanged(std::function<void()> cb) { m_onEnablingChanged = std::move(cb); }

    // An applied source update invalidates the browser's last review.
    void setOnSourceUpdated(std::function<void(const std::string& sourceName)> cb) {
      m_onSourceUpdated = std::move(cb);
    }

    // Called after a disabled plugin has been enabled successfully.
    void setOnEnabled(std::function<void(std::string_view pluginId)> cb) { m_onEnabled = std::move(cb); }

    // Resolve source roots + enabled filter from config and (re)scan the registry.
    // Reconcile local manifest edits even when config is unchanged. Unchanged
    // config and manifests leave the registry and running entries alone.
    void refresh();

    // Installs and enables a plugin, or replaces the copy of one that is already enabled.
    // The browser supplies the exact offering reviewed by the user. The CLI resolves by ID.
    // Both complete asynchronously, including validation of path sources.
    EnableResult
    enable(std::string_view pluginId, const pollen::desktop::ipc::community::PluginStatus* reviewed = nullptr);

    // Whether a git-source plugin's background export is currently in flight.
    bool isEnabling(std::string_view pluginId) const;
    bool activationPending() const { return !m_enabling.empty(); }

    // Whether the plugin's files are present on disk under one of the enabled sources
    // (a git source's export root or a path source's tree). Filesystem-only, no network,
    // so UI can query it per frame; false while a git export is still in flight.
    bool isMaterialized(std::string_view pluginId) const;

    // Disable a plugin by id and persist. Code stays on disk; settings are retained.
    void disable(std::string_view pluginId);

    // Disable a plugin and delete its downloaded files. Its settings and data are retained.
    EnableResult remove(std::string_view pluginId);

    // Every plugin offered by the local dev source + each configured source, with
    // its compatibility and active state. For the management CLI / settings browser.
    // `access` gates git catalog reads: Network (clone / lazy-fetch, worker threads
    // only) or LocalOnly (safe on the main thread, e.g. the IPC handler).
    std::vector<pollen::desktop::ipc::community::PluginStatus> list(CatalogAccess access) const;

    // Update enabled git sources scoped by the background auto-update mode
    // (None = nothing, Official = only the built-in official source, All = every
    // enabled git source). Backs the background auto-update tick and the store's
    // "update all" action (All).
    void updateAutoUpdateScope(PluginAutoUpdateMode mode);

    // Set the global background auto-update mode ([plugins].auto_update).
    // Backs the "auto-update plugins" settings dropdown; the mode is applied
    // per source by the auto-update tick.
    void setAutoUpdateMode(PluginAutoUpdateMode mode);

    // Add (or replace) a source and refresh.
    void addSource(const PluginSourceConfig& source);

    // Fetch a git source off-thread and export compatible enabled plugins that its
    // catalog owns by exact id. Incompatible or failed plugin exports keep their
    // previous copy without blocking the source revision or unrelated exports; later
    // updates reconcile copies that do not match the catalog. Re-scans on the main
    // thread. No-op for path / unknown sources.
    void update(const std::string& sourceName);

    // Remove a source: delete its git repo cache and exported runtime files, disable
    // its plugins, drop it from config. Path sources keep their externally-owned
    // directory.
    void removeSource(std::string sourceName);

  private:
    std::optional<PluginSourceConfig> findSource(std::string_view name) const;
    // The work behind update(name), on the exact configured source. Callers that
    // already hold the matched PluginSourceConfig must use this directly rather
    // than resolving by name again.
    void updateSource(const PluginSourceConfig& source);
    // Plugin ids offered by the implicit local dev source.
    std::unordered_set<std::string> localPluginIds() const;
    // Re-derive any enabled git-source plugin missing from disk, per source on a worker
    // thread (catalog reads and exports lazy-fetch blobs from the blobless clone, so
    // even a present repo can hit the network); startup never blocks on it.
    void ensureEnabledMaterialized(const PluginsConfig& plugins) const;
    // Export the enabled plugins a present repo ships. Reads and exports can lazy-fetch
    // blobs (network-bound); worker threads only.
    bool materializeEnabledFromRepo(
        const PluginSourceConfig& source, const std::filesystem::path& repoRoot, const std::vector<std::string>& enabled
    ) const;
    // Worker thread: prepare the source cache (clone / repair / rebind origin), then
    // materialize its enabled plugins, rebuilding the bar via m_onChanged once an
    // export lands.
    void spawnMaterializeEnabled(
        PluginSourceConfig source, std::filesystem::path repoRoot, std::vector<std::string> enabled
    ) const;

    ConfigService& m_config;
    std::function<void()> m_onChanged;
    std::function<void()> m_onEnablingChanged;
    std::function<void(const std::string& sourceName)> m_onSourceUpdated;
    std::function<void(std::string_view pluginId)> m_onEnabled;
    // Git-source plugins whose runtime export is running on a worker thread. Touched
    // only on the main thread (enable() inserts, the DeferredCall completion erases).
    std::unordered_set<std::string> m_enabling;
    PluginsConfig m_lastApplied;
    // Applied runtime snapshot; only updated on the main thread, including
    // deferred completions of const source-materialization operations.
    mutable std::map<std::string, std::pair<std::filesystem::path, std::string>> m_lastManifests;
    bool m_applied = false;
  };

} // namespace scripting
