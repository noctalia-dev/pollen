#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace umbriel {
  class DesktopState;
}

namespace scripting {
  struct ScriptSnapshot;

  // Hosts of IPC-capable plugin entries implement this interface and register
  // with the router for their lifetime.
  class PluginIpcEndpoint {
  public:
    enum class [[nodiscard]] DispatchResult {
      Handled,
      MissingHost,
      MissingCallback,
      Failed,
    };

    virtual ~PluginIpcEndpoint() = default;

    virtual std::string_view ipcEntryId() const = 0;    // "author/plugin:entry"
    virtual std::string_view ipcOutputName() const = 0; // connector, or empty
    virtual std::string_view ipcBarName() const = 0;    // bar name, or empty for non-bar surfaces
    virtual DispatchResult
    dispatchIpc(std::string_view event, std::string_view payload, const ScriptSnapshot& snapshot) = 0;
  };

  // Routes `pollen-msg plugin-dispatch <author/plugin:entry> <target> <event> [payload]`
  // to registered endpoints. Owned by the plugin layer, not by any UI surface.
  class PluginIpcRouter {
  public:
    static PluginIpcRouter& instance();

    void setPlatform(umbriel::DesktopState* platform) { m_platform = platform; }

    void registerEndpoint(PluginIpcEndpoint* endpoint);
    void unregisterEndpoint(PluginIpcEndpoint* endpoint);

    // Returns the number of instances that handled the event.
    std::expected<int, std::string>
    dispatch(std::string_view entryId, std::string_view target, std::string_view event, std::string_view payload) const;

  private:
    std::vector<PluginIpcEndpoint*> m_endpoints;
    umbriel::DesktopState* m_platform = nullptr;
  };

} // namespace scripting
