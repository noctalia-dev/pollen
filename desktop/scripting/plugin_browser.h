#pragma once

#include "config/types/plugins.h"
#include "pollen-desktop-ipc/community_plugins.h"
#include "scripting/plugin_catalog.h"

#include <memory>
#include <optional>

class ConfigService;
class IpcService;

namespace scripting {
  class PluginManager;

  pollen::desktop::ipc::community::PluginCatalog buildPluginCatalog(const PluginsConfig& plugins, CatalogAccess access);

  class PluginBrowser {
  public:
    PluginBrowser(ConfigService& config, PluginManager& manager) : m_config(config), m_manager(manager) {}
    void registerIpc(IpcService& service);
    void invalidate() { m_snapshot.reset(); }

  private:
    struct Snapshot;
    bool current() const;
    const pollen::desktop::ipc::community::PluginCatalog& catalog(std::optional<bool> refresh);
    ConfigService& m_config;
    PluginManager& m_manager;
    std::shared_ptr<Snapshot> m_snapshot;
    std::string m_pending;
  };
} // namespace scripting
