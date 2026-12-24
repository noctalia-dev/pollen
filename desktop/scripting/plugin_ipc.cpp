#include "scripting/plugin_ipc.h"

#include "config/config_types.h"
#include "scripting/script_runtime_types.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <format>
#include <string>

namespace scripting {

  PluginIpcRouter& PluginIpcRouter::instance() {
    static PluginIpcRouter router;
    return router;
  }

  void PluginIpcRouter::registerEndpoint(PluginIpcEndpoint* endpoint) {
    if (endpoint != nullptr) {
      m_endpoints.push_back(endpoint);
    }
  }

  void PluginIpcRouter::unregisterEndpoint(PluginIpcEndpoint* endpoint) { std::erase(m_endpoints, endpoint); }

  std::expected<int, std::string> PluginIpcRouter::dispatch(
      std::string_view entryId, std::string_view target, std::string_view event, std::string_view payload
  ) const {
    const auto sep = target.find(':');
    const auto outputSelector = target.substr(0, sep);
    const auto barName = sep == std::string_view::npos ? std::string_view{} : target.substr(sep + 1);
    if (outputSelector.empty() || (sep != std::string_view::npos && barName.empty())) {
      return std::unexpected("expected a plugin target in the form <target>[:<bar-name>]");
    }

    ScriptSnapshot snapshot;
    if (m_platform != nullptr) {
      if (const auto* info = m_platform->wayland().outputs().find(m_platform->preferredInteractiveOutput())) {
        snapshot.focusedOutputName = info->connectorName;
      }
    }

    const bool allOutputs = outputSelector == "all";
    std::string_view connector;
    if (outputSelector == "focused") {
      connector = snapshot.focusedOutputName;
    } else if (!allOutputs && m_platform != nullptr) {
      const std::string selector(outputSelector);
      for (const auto& output : m_platform->wayland().outputs()) {
        if (outputMatchesSelector(selector, output)) {
          if (!connector.empty()) {
            return std::unexpected(
                std::format("target '{}' matched multiple outputs; use a connector name or 'all'", target)
            );
          }
          connector = output.connectorName;
        }
      }
    }

    std::vector<PluginIpcEndpoint*> candidates;
    bool isSingleton = false;
    for (auto* e : m_endpoints) {
      if (e->ipcEntryId() != entryId || (!barName.empty() && e->ipcBarName() != barName)) {
        continue;
      }
      const auto output = e->ipcOutputName();
      if (allOutputs || (!connector.empty() && output == connector)) {
        candidates.push_back(e);
      } else if (output.empty()) {
        isSingleton = true;
      }
    }

    if (candidates.empty()) {
      if (isSingleton) {
        return std::unexpected(std::format("'{}' is a service-style entry with no output; use target 'all'", entryId));
      }
      return std::unexpected(std::format("no plugin entry matched '{}' on target '{}'", entryId, target));
    }
    if (!allOutputs && candidates.size() > 1) {
      return std::unexpected(
          std::format("target '{}' matched multiple plugin instances; use '<target>:<bar-name>' or 'all'", target)
      );
    }

    int handled = 0;
    int failed = 0;
    bool missingHost = false;
    for (auto* e : candidates) {
      switch (e->dispatchIpc(event, payload, snapshot)) {
      case PluginIpcEndpoint::DispatchResult::Handled:
        ++handled;
        break;
      case PluginIpcEndpoint::DispatchResult::Failed:
        ++failed;
        break;
      case PluginIpcEndpoint::DispatchResult::MissingHost:
        missingHost = true;
        break;
      case PluginIpcEndpoint::DispatchResult::MissingCallback:
        break;
      }
    }

    if (failed > 0) {
      if (handled > 0) {
        return std::unexpected(std::format("dispatched {}, failed {}", handled, failed));
      }
      return std::unexpected("plugin onIpc callback failed");
    }
    if (handled > 0) {
      return handled;
    }
    if (missingHost) {
      return std::unexpected("matched plugin entry is not ready");
    }
    return std::unexpected("matched plugin entry has no onIpc callback");
  }

} // namespace scripting
