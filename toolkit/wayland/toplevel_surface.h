#pragma once

#include "wayland/surface.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct wl_array;
struct wl_output;
struct xdg_surface;
struct xdg_toplevel;
struct zxdg_toplevel_decoration_v1;

struct ToplevelSurfaceConfig {
  std::uint32_t width = 720;
  std::uint32_t height = 480;
  std::uint32_t minWidth = 0;
  std::uint32_t minHeight = 0;
  std::string title;
  std::string appId;
};

class ToplevelSurface : public Surface {
public:
  explicit ToplevelSurface(WaylandConnection& connection);
  ~ToplevelSurface() override;

  using Surface::initialize;
  bool initialize() override { return false; }
  bool initialize(wl_output* output, const ToplevelSurfaceConfig& config);

  void setClosedCallback(std::function<void()> callback);
  // Asked before the window closes. Returning false keeps it open.
  void setCloseRequestCallback(std::function<bool()> callback);
  void setMinSize(std::uint32_t minWidth, std::uint32_t minHeight);
  void beginMove(std::uint32_t serial);
  void beginResize(std::uint32_t serial, std::uint32_t edges);
  void minimize();
  void toggleMaximized();
  void toggleFullscreen();
  void setTitle(const std::string& title);
  // Off by default: the compositor chooses who draws the window controls. On asks to draw them here. The
  // compositor's decision takes effect with xdg_surface.configure, including changes while mapped.
  void setPreferCSD(bool enabled);
  // When disabled, request an undecorated window and suppress our buttons regardless of the reply.
  void setWindowControlsEnabled(bool enabled);
  bool showsWindowControls() const noexcept { return m_windowControlsEnabled && !m_serverDecorated && !m_fullscreen; }
  bool supportsSSD() const noexcept { return m_decoration != nullptr; }
  void showWindowMenu(std::uint32_t serial, std::int32_t x, std::int32_t y);
  // Unless the close request is refused, stops the window and notifies its owner once; does not destroy this object.
  void close();

  // Borrowed role access. Register hooks before initialize(): created runs before the
  // initial commit, destroying before the role is released (also after failed initialization).
  // Hook owners must outlive the surface; destroying must not throw. Applications own
  // attached extension objects and must release them from destroying, not destroy the role.
  void setRoleLifecycleCallbacks(std::function<void(xdg_toplevel*)> created, std::function<void()> destroying);
  xdg_toplevel* xdgToplevel() const noexcept { return m_toplevel; }
  // Last state committed with xdg_surface.configure, visible to the configure callback.
  bool maximized() const noexcept { return m_maximized; }
  bool fullscreen() const noexcept { return m_fullscreen; }
  bool activated() const noexcept { return m_activated; }
  bool suspended() const noexcept { return m_suspended; }
  bool serverDecorated() const noexcept { return m_serverDecorated; }
  bool canMinimize() const noexcept { return m_capabilities.minimize; }
  bool canMaximize() const noexcept { return m_capabilities.maximize; }

  xdg_surface* xdgSurface() const noexcept { return m_xdgSurface; }

  static void handleXdgSurfaceConfigure(void* data, xdg_surface* surface, std::uint32_t serial);
  static void handleToplevelConfigure(
      void* data, xdg_toplevel* toplevel, std::int32_t width, std::int32_t height, wl_array* states
  );
  static void handleToplevelClose(void* data, xdg_toplevel* toplevel);
  static void
  handleToplevelConfigureBounds(void* data, xdg_toplevel* toplevel, std::int32_t width, std::int32_t height);
  static void handleToplevelWmCapabilities(void* data, xdg_toplevel* toplevel, wl_array* capabilities);

private:
  // Older xdg-shell versions do not send wm_capabilities.
  struct Capabilities {
    bool minimize = true;
    bool maximize = true;
  };
  void destroyRoleObjects();
  void requestDecorationMode();

  xdg_surface* m_xdgSurface = nullptr;
  xdg_toplevel* m_toplevel = nullptr;
  zxdg_toplevel_decoration_v1* m_decoration = nullptr;
  bool m_preferCSD = false;
  bool m_windowControlsEnabled = true;
  bool m_serverDecorated = false;
  bool m_pendingServerDecorated = false;
  Capabilities m_capabilities;
  Capabilities m_pendingCapabilities;
  std::function<void()> m_closedCallback;
  std::function<bool()> m_closeRequestCallback;
  std::function<void(xdg_toplevel*)> m_roleCreatedCallback;
  std::function<void()> m_roleDestroyingCallback;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
  std::uint32_t m_pendingWidth = 0;
  std::uint32_t m_pendingHeight = 0;
  bool m_maximized = false, m_fullscreen = false, m_activated = false, m_suspended = false;
  bool m_pendingMaximized = false, m_pendingFullscreen = false, m_pendingActivated = false, m_pendingSuspended = false;
};
