#include "scripting/plugin_browser.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/community_plugins_json.h"
#include "pollen-desktop-ipc/community_templates.h"
#include "scripting/plugin_git.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_manager.h"
#include "scripting/plugin_manifest.h"
#include "scripting/plugin_source_locks.h"
#include "scripting/plugin_source_paths.h"
#include "scripting/script_io_pool.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <ranges>
#include <unordered_set>

namespace scripting {
  namespace ipc = pollen::desktop::ipc;
  namespace wire = ipc::community;
  using wire::PluginCatalog;
  using wire::State;

  PluginCatalog
  buildPluginCatalog(const PluginsConfig& plugins, CatalogAccess access, const SourceGenerations& generations) {
    PluginCatalog out{.state = State::Ready};
    std::unordered_set<std::string> seen;
    const std::unordered_set<std::string> enabled(plugins.enabled.begin(), plugins.enabled.end());
    bool readable = false;
    const auto collect = [&](const PluginSourceConfig& source, bool local) {
      const auto it = generations.find(source.name);
      auto catalog = discoverCatalog(source, access, it == generations.end() ? nullptr : &it->second);
      if (!catalog.ok) {
        if (!local) {
          out.failedSources.push_back(source.name);
          out.gitMissing |= source.kind == PluginSourceKind::Git && !plugin_git::available();
        }
        return;
      }
      readable |= !local;
      const bool git = source.kind == PluginSourceKind::Git;
      const bool official = sourceInAutoUpdateScope(source, PluginAutoUpdateMode::Official);
      const auto root = plugin_paths::registryRoot(source);
      for (auto& entry : catalog.entries) {
        if (!seen.insert(entry.id).second) {
          continue;
        }
        const auto subdir = pluginSubdirFromId(entry.id);
        if (!subdir || root.empty()) {
          continue;
        }
        const auto path = root / *subdir / "plugin.toml";
        std::error_code ec;
        auto installed = std::filesystem::is_regular_file(path, ec) ? parsePluginManifest(path, nullptr) : std::nullopt;
        if (installed && installed->id != entry.id) {
          installed.reset();
        }
        const bool active = enabled.contains(entry.id);
        const bool update = git
            && active
            && installed
            && entry.compatible
            && (installed->version != entry.resolvedVersion
                || installed->pluginApiVersion != entry.resolvedPluginApiVersion);
        out.plugins.push_back({
            .id = std::move(entry.id),
            .name = std::move(entry.name),
            .author = std::move(entry.author),
            .icon = std::move(entry.icon),
            .description = std::move(entry.description),
            .license = std::move(entry.license),
            .dependencies = std::move(entry.dependencies),
            .source = source.name,
            .git = git,
            .official = official,
            .local = local,
            .compatible = entry.compatible,
            .deprecated = entry.deprecated,
            .enabled = active,
            .materialized = installed.has_value(),
            .version = installed ? std::move(installed->version) : entry.resolvedVersion,
            .resolvedVersion = entry.resolvedVersion,
            .resolvedRevision = std::move(entry.resolvedRevision),
            .updateAvailable = update,
            .availableVersion = update ? std::move(entry.resolvedVersion) : std::string{},
            .heldBack = entry.heldBack,
            .latestVersion = entry.heldBack ? std::move(entry.version) : std::string{},
            .latestPluginApiVersion = entry.heldBack ? entry.pluginApiVersion : 0,
        });
      }
    };
    // Visit winners first, the reverse of the registry's last-manifest-wins scan.
    if (const auto local = plugin_paths::localSourceRoot(); !local.empty()) {
      collect({.kind = PluginSourceKind::Path, .name = "local", .location = local.string()}, true);
    }
    for (const auto& source : std::views::reverse(plugins.sources)) {
      if (source.enabled) {
        collect(source, false);
      }
    }
    if (!readable && out.plugins.empty() && !out.failedSources.empty()) {
      out.state = State::Failed;
    }
    return out;
  }

  struct PluginBrowser::Snapshot {
    using Clock = std::chrono::steady_clock;
    using Freshness = std::map<std::pair<std::string, std::string>, Clock::time_point>;
    PluginsConfig plugins;
    bool offline = false;
    PluginCatalog result{.state = State::Loading};
    Freshness fetched;
  };

  bool PluginBrowser::current() const {
    const auto& config = m_config.config();
    return m_snapshot
        && m_snapshot->offline == config.shell.offlineMode
        && m_snapshot->plugins.sources == config.plugins.sources
        && m_snapshot->plugins.enabled == config.plugins.enabled;
  }

  const PluginCatalog& PluginBrowser::catalog(std::optional<bool> refresh) {
    static const PluginCatalog loading{.state = State::Loading};
    if (!m_pending.empty() && m_manager.isEnabling(m_pending)) {
      return loading;
    }
    if (current() && m_pending.empty() && (!refresh || m_snapshot->result.state == State::Loading)) {
      return m_snapshot->result;
    }
    // After activation, report what's on disk without waiting for another network operation.
    const bool reconcile = !m_pending.empty() && !refresh;
    m_pending.clear();
    const auto& config = m_config.config();
    auto next = std::make_shared<Snapshot>();
    next->plugins.sources = config.plugins.sources;
    next->plugins.enabled = config.plugins.enabled;
    next->offline = config.shell.offlineMode;
    Snapshot::Freshness fetched;
    if (m_snapshot && !refresh.value_or(false)) {
      fetched = std::move(m_snapshot->fetched);
    }
    m_snapshot = next;
    // The worker reads immutable inputs. Only publish to the snapshot it started with.
    SourceGenerations generations;
    if (!next->offline && !reconcile) {
      for (const auto& source : next->plugins.sources) {
        if (source.enabled && source.kind == PluginSourceKind::Git) {
          generations.emplace(source.name, plugin_source_locks::generation(source.name));
        }
      }
    }
    const bool queued = ScriptIoPool::instance().post([next, reconcile, generations = std::move(generations),
                                                       fetched = std::move(fetched)]() mutable {
      using Clock = Snapshot::Clock;
      const auto now = Clock::now();
      Snapshot::Freshness fresh;
      std::vector<std::string> stale;
      for (const auto& source : next->plugins.sources) {
        if (next->offline || source.kind != PluginSourceKind::Git || !source.enabled) {
          continue;
        }
        const auto key = std::pair{source.name, source.location};
        if (auto it = fetched.find(key); it != fetched.end() && now - it->second < std::chrono::minutes(15)) {
          fresh.insert(*it);
          continue;
        }
        if (reconcile) {
          continue;
        }
        const auto repo = plugin_paths::gitRepoRoot(source);
        std::error_code ec;
        auto lock = plugin_source_locks::acquire(source.name);
        if (generations.at(source.name).expired()) {
          continue;
        }
        // Discovery clones missing sources. Fetch only moves FETCH_HEAD, not the installed revision.
        if (!repo.empty()
            && std::filesystem::exists(repo / ".git", ec)
            && (!plugin_git::ensureRepo(repo, source.location) || !plugin_git::fetch(repo))) {
          stale.push_back(source.name);
        } else {
          fresh.emplace(key, now);
        }
      }
      auto result = buildPluginCatalog(
          next->plugins, next->offline || reconcile ? CatalogAccess::LocalOnly : CatalogAccess::Network, generations
      );
      if (next->offline) {
        result.state = State::Offline;
      }
      for (auto& name : stale) {
        if (!std::ranges::contains(result.failedSources, name)) {
          result.failedSources.push_back(std::move(name));
        }
      }
      std::erase_if(fresh, [&](const auto& pair) {
        return std::ranges::contains(result.failedSources, pair.first.first);
      });
      result.catalogId = StringUtils::generateUuid();
      DeferredCall::callLater([target = std::weak_ptr(next), result = std::move(result),
                               fresh = std::move(fresh)]() mutable {
        if (auto snapshot = target.lock()) {
          snapshot->result = std::move(result);
          snapshot->fetched = std::move(fresh);
        }
      });
    });
    if (!queued) {
      next->result.state = State::Failed;
    }
    return next->result;
  }

  void PluginBrowser::registerIpc(IpcService& service) {
    registerSourceIpc(service);
    service.bindRequest(ipc::cmd::pluginCatalog, [this](const nlohmann::json& request) -> IpcService::Result {
      std::optional<bool> refresh;
      if (auto it = request.find(wire::kRefreshCatalog); it != request.end()) {
        if (!it->is_boolean()) {
          return std::unexpected("invalid plugin catalog refresh");
        }
        refresh = it->get<bool>();
      }
      return nlohmann::json(catalog(refresh));
    });
    service.bindRequest(ipc::cmd::pluginChange, [this](const nlohmann::json& request) -> IpcService::Result {
      using enum wire::PluginAction;
      wire::PluginChange change;
      try {
        request.get_to(change);
      } catch (const nlohmann::json::exception&) {
        return std::unexpected(wire::kInvalidPluginChange);
      }
      if (!isValidPluginId(change.id) || change.catalogId.empty() || change.action == Invalid) {
        return std::unexpected(wire::kInvalidPluginChange);
      }
      if (!m_pending.empty() || m_manager.isEnabling(change.id)) {
        return std::unexpected(wire::kPluginBusy);
      }
      if (!current() || change.catalogId != m_snapshot->result.catalogId) {
        return std::unexpected(wire::kPluginCatalogChanged);
      }
      const auto& rows = m_snapshot->result.plugins;
      const auto row = std::ranges::find(rows, change.id, &wire::PluginStatus::id);
      if (change.action == Enable || change.action == Update) {
        // Enabling an enabled plugin installs the reviewed release over the current copy.
        const bool applies = row != rows.end() && (change.action == Update ? row->updateAvailable : !row->enabled);
        if (!applies || !row->compatible || (row->git && m_snapshot->offline)) {
          return std::unexpected(wire::kPluginUnavailable);
        }
        if (auto result = m_manager.enable(change.id, &*row); !result.ok) {
          return std::unexpected(std::move(result.error));
        }
      } else if (change.action == Uninstall) {
        if (row == rows.end() || !row->git || !row->materialized) {
          return std::unexpected(wire::kPluginUnavailable);
        }
        if (auto result = m_manager.remove(change.id); !result.ok) {
          return std::unexpected(std::move(result.error));
        }
      } else {
        if (!std::ranges::contains(m_config.config().plugins.enabled, change.id)) {
          return std::unexpected(wire::kPluginUnavailable);
        }
        m_manager.disable(change.id);
        if (std::ranges::contains(m_config.config().plugins.enabled, change.id)) {
          return std::unexpected(wire::kPluginSaveFailed);
        }
      }
      m_pending = std::move(change.id);
      return true;
    });
  }
} // namespace scripting
