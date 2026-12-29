#pragma once

#include "shell/wayland/ext_foreign_toplevels.h"
#include "shell/wayland/wayland_toplevels.h"
#include "wayland/wayland_extension.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class WaylandConnection;
struct ext_foreign_toplevel_handle_v1;
struct wl_output;

// wlr-foreign-toplevel-management and ext-foreign-toplevel-list clients. ext handles carry the exact identifiers
// Umbriel's IPC uses, plus icons, and feed toplevel capture; the wlr manager reports the active window and
// fullscreen state.
class ForeignToplevels final : public WaylandExtension {
public:
  using ChangeCallback = std::function<void()>;

  explicit ForeignToplevels(WaylandConnection& connection);

  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;

  void setChangeCallback(ChangeCallback callback);

  std::optional<ActiveToplevel> activeToplevel() const;
  wl_output* activeToplevelOutput() const;
  bool hasFullscreenToplevel() const;
  WaylandToplevels& management() { return m_wlr; }
  ext_foreign_toplevel_handle_v1* extHandleForIdentifier(std::string_view identifier) const;
  std::pair<std::string, std::shared_ptr<const ToplevelIconPixels>>
  iconForIdentifier(std::string_view identifier) const;

private:
  WaylandConnection& m_connection;
  WaylandToplevels m_wlr;
  WaylandExtForeignToplevels m_ext;
};
