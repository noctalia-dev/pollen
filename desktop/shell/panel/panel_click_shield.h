#pragma once

#include "wayland/popup_grab_host.h"
#include "wayland/surface.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class WaylandConnection;
struct wl_buffer;
struct wl_output;
struct wl_surface;
struct wp_viewport;
struct zwlr_layer_surface_v1;

// The shield belongs on Overlay even when the panel is on Top: pinned windows
// sit between those layers. Cut out the panel and bars regardless of stacking.
//
// Buffer strategy: a single shared 1×1 fully-transparent SHM buffer is
// stretched to the per-shield surface size via wp_viewport. Cost is ~4 bytes
// regardless of resolution or output count.
class PanelClickShield : public PopupGrabHost {
public:
  using ExcludeProvider = std::function<std::vector<InputRect>(wl_output*)>;

  PanelClickShield() = default;
  ~PanelClickShield() override;

  PanelClickShield(const PanelClickShield&) = delete;
  PanelClickShield& operator=(const PanelClickShield&) = delete;

  void initialize(WaylandConnection& wayland);

  // Map a fullscreen shield on each of the given outputs and track grabbing popups.
  void activate(const std::vector<wl_output*>& outputs, const ExcludeProvider& excludeProvider);
  // Exclude the panel's output-local input rect from its co-output shield.
  void setPanelInputRect(wl_output* output, InputRect rect);
  void setAttachedPopupOpen(bool open);

  // Track grabbing menus, including select dropdowns, until the last submenu closes.
  void registerPopupSurface(wl_surface* surface) override;
  void unregisterPopupSurface(wl_surface* surface) override;

  // Tear down all shields but keep tracking popups. Idempotent.
  void hide();
  // Tear down all shields and forget the grabbing popups. Idempotent.
  void deactivate();

  // Public so the C-callback bridge in panel_click_shield.cpp can dispatch.
  static void handleConfigure(
      void* data, zwlr_layer_surface_v1* layerSurface, std::uint32_t serial, std::uint32_t width, std::uint32_t height
  );
  static void handleClosed(void* data, zwlr_layer_surface_v1* layerSurface);

private:
  struct Shield {
    PanelClickShield* owner = nullptr;
    wl_output* output = nullptr;
    wl_surface* surface = nullptr;
    zwlr_layer_surface_v1* layerSurface = nullptr;
    wp_viewport* viewport = nullptr;
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool configured = false;
    bool bufferAttached = false;
    std::vector<InputRect> excludeRects;
    std::optional<InputRect> panelInputRect;
  };

  void createShields(const std::vector<wl_output*>& outputs, const ExcludeProvider& excludeProvider);
  void updatePopupLayer();
  bool ensureSharedBuffer();
  std::unique_ptr<Shield> createShield(wl_output* output, std::vector<InputRect> excludeRects);
  void destroyShield(Shield& shield);
  void applyConfigured(Shield& shield, std::uint32_t width, std::uint32_t height);
  void applyInputRegion(Shield& shield);

  WaylandConnection* m_wayland = nullptr;
  wl_buffer* m_buffer = nullptr;
  std::unordered_set<wl_surface*> m_grabbingPopups;
  bool m_attachedPopupOpen = false;
  bool m_popupActive = false;
  std::unordered_map<wl_output*, std::unique_ptr<Shield>> m_shields;
};
