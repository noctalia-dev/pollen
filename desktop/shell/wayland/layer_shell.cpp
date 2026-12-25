#include "shell/wayland/layer_shell.h"

#include "shell/wayland/layer_surface.h"
#include "wayland/wayland_connection.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <algorithm>
#include <sys/mman.h>
#include <unistd.h>

namespace {

  constexpr std::uint32_t kLayerShellVersion = 4;

} // namespace

LayerShell::LayerShell(WaylandConnection& connection) : m_connection(connection) {}

wl_buffer* LayerShell::transparentPixel() {
  if (m_transparentPixel != nullptr || m_connection.shm() == nullptr) {
    return m_transparentPixel;
  }
  constexpr int stride = 4;
  const int fd = memfd_create("pollen-transparent-pixel", MFD_CLOEXEC);
  if (fd < 0) {
    return nullptr;
  }
  // ftruncate zero-fills the pixel, including its alpha channel.
  wl_shm_pool* pool = ftruncate(fd, stride) == 0 ? wl_shm_create_pool(m_connection.shm(), fd, stride) : nullptr;
  close(fd);
  if (pool != nullptr) {
    m_transparentPixel = wl_shm_pool_create_buffer(pool, 0, 1, 1, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
  }
  return m_transparentPixel;
}

void LayerShell::onGlobal(
    wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version
) {
  if (interface == zwlr_layer_shell_v1_interface.name) {
    const auto bindVersion = std::min(version, kLayerShellVersion);
    m_layerShell = static_cast<zwlr_layer_shell_v1*>(
        wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, bindVersion)
    );
  }
}

void LayerShell::releaseGlobals() {
  if (m_transparentPixel != nullptr) {
    wl_buffer_destroy(m_transparentPixel);
    m_transparentPixel = nullptr;
  }
  if (m_layerShell != nullptr) {
    zwlr_layer_shell_v1_destroy(m_layerShell);
    m_layerShell = nullptr;
  }
  m_surfaces.clear();
}

void LayerShell::registerSurface(const LayerSurface& layerSurface) {
  if (layerSurface.wlSurface() != nullptr && layerSurface.layerSurface() != nullptr) {
    m_surfaces[layerSurface.wlSurface()] = &layerSurface;
  }
}

void LayerShell::unregisterSurface(wl_surface* surface) {
  if (surface != nullptr) {
    m_surfaces.erase(surface);
  }
}

zwlr_layer_surface_v1* LayerShell::layerSurfaceFor(wl_surface* surface) const noexcept {
  const LayerSurface* owner = layerSurfaceOwnerFor(surface);
  return owner != nullptr ? owner->layerSurface() : nullptr;
}

const LayerSurface* LayerShell::layerSurfaceOwnerFor(wl_surface* surface) const noexcept {
  if (surface == nullptr) {
    return nullptr;
  }
  const auto it = m_surfaces.find(surface);
  return it != m_surfaces.end() ? it->second : nullptr;
}

PopupParentAttach LayerShell::popupAttach(zwlr_layer_surface_v1* layerSurface) {
  if (layerSurface == nullptr) {
    return {};
  }
  return [layerSurface](xdg_popup* popup) { zwlr_layer_surface_v1_get_popup(layerSurface, popup); };
}

PopupKeyboardGrab LayerShell::popupKeyboardGrab(wl_surface* surface) {
  return [this, surface] -> std::function<void()> {
    zwlr_layer_surface_v1* layerSurface = layerSurfaceFor(surface);
    if (layerSurface == nullptr) {
      return {};
    }
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        layerSurface, static_cast<std::uint32_t>(LayerShellKeyboard::OnDemand)
    );
    wl_surface_commit(surface);
    return [this, surface, layerSurface] {
      // A bar rebuild or output removal can destroy the parent while the popup is open, freeing
      // its proxies, so only touch it while it is still registered.
      if (layerSurfaceFor(surface) != layerSurface) {
        return;
      }
      zwlr_layer_surface_v1_set_keyboard_interactivity(
          layerSurface, static_cast<std::uint32_t>(LayerShellKeyboard::None)
      );
      wl_surface_commit(surface);
    };
  };
}
