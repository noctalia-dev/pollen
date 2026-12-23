#pragma once

#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/scroll_view.h"
#include "wayland/popup_surface.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class ConfigService;
class RenderContext;
class WaylandConnection;
struct PointerEvent;
struct wl_output;
struct wl_surface;
struct zwlr_layer_surface_v1;

struct TrayMenuPopupCallbacks {
  std::function<void(const ContextMenuControlEntry&)> onActivate;
  std::function<void(const ContextMenuControlEntry&, float rowCenterY)> onSubmenuOpen;
  std::function<void()> onDismissed;
};

// One popup of a tray menu, either the menu itself or a submenu: its surface, scene, scrolling and pointer state.
class TrayMenuPopup {
public:
  TrayMenuPopup(
      WaylandConnection& wayland, RenderContext& renderContext, ConfigService* config, wl_output* output,
      std::vector<ContextMenuControlEntry> entries, TrayMenuPopupCallbacks callbacks
  );
  ~TrayMenuPopup();

  TrayMenuPopup(const TrayMenuPopup&) = delete;
  TrayMenuPopup& operator=(const TrayMenuPopup&) = delete;

  // The popup fills in its own size, constraints and grab; `placement` supplies the anchor and serial.
  bool
  openOnLayer(zwlr_layer_surface_v1* parent, PopupSurfaceConfig placement, ContextSubmenuDirection submenuDirection);
  // Opens next to the row of `parent` centered at rowCenterY, on the parent's submenu side if it has room.
  bool openBesideRow(const TrayMenuPopup& parent, float rowCenterY);

  void setEntries(std::vector<ContextMenuControlEntry> entries);
  bool sizeMatchesEntries() const;
  void resizeToEntries();
  void requestLayout();

  // Whether the event belongs to this popup, by surface or because the pointer is still inside.
  bool receives(const PointerEvent& event) const noexcept;
  // Returns whether the event was consumed. Handling a button may destroy this popup.
  bool onPointerEvent(const PointerEvent& event);

  bool ownsSurface(wl_surface* surface) const noexcept;
  wl_output* output() const noexcept { return m_output; }

private:
  float contentScale() const noexcept;
  std::uint32_t desiredWidth() const;
  std::uint32_t desiredHeight() const;
  void applySizeAndGrab(PopupSurfaceConfig& config) const;
  void prepareFrame(bool needsLayout);
  void buildScene(std::uint32_t width, std::uint32_t height);

  WaylandConnection& m_wayland;
  RenderContext& m_renderContext;
  ConfigService* m_config = nullptr;
  wl_output* m_output = nullptr;
  std::vector<ContextMenuControlEntry> m_entries;
  TrayMenuPopupCallbacks m_callbacks;

  std::unique_ptr<PopupSurface> m_surface;
  std::unique_ptr<Node> m_sceneRoot;
  InputDispatcher m_inputDispatcher;
  bool m_pointerInside = false;
  ContextSubmenuDirection m_submenuDirection = ContextSubmenuDirection::Right;
  ScrollViewState m_scrollState;
  // Opening a submenu from a click dispatches Wayland events, which can dismiss the menu and destroy this popup.
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};
