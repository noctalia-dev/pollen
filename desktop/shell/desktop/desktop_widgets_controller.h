#pragma once

#include "shell/desktop/desktop_widget_services.h"
#include "shell/desktop/wallpaper_mask.h"
#include "shell/dialogs/layer_popup_host.h"

#include <cstdint>
#include <functional>
#include <memory>

class DesktopWidgetsEditor;
class DesktopWidgetsHost;
class IpcService;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;

class DesktopWidgetsController {
public:
  DesktopWidgetsController();
  ~DesktopWidgetsController();

  DesktopWidgetsController(const DesktopWidgetsController&) = delete;
  DesktopWidgetsController& operator=(const DesktopWidgetsController&) = delete;

  void initialize(const DesktopWidgetServices& services);

  void registerIpc(IpcService& ipc);
  void onOutputChange();
  void onSecondTick();
  // True when a visible widget renders a value that changes every second.
  bool wantsSecondTicks() const;
  void requestUpdate();
  void requestLayout();
  void requestRedraw();
  void setWallpaperMask(std::uint64_t ownerId, const std::string& outputName, std::optional<OutputWallpaperMask> mask);
  void clearWallpaperMasks(std::uint64_t ownerId);

  bool exitEdit(bool discard = false);
  void setOnEnterEditCallback(std::function<void()> callback);

  // Runtime overrides last until restart or an explicit change to the saved enable toggle.
  enum class RuntimeVisibility : std::uint8_t { FollowConfig, ForceShown, ForceHidden };
  void setRuntimeVisibility(RuntimeVisibility visibility);
  void toggleRuntimeVisibility();
  bool isEffectivelyVisible() const noexcept;

  bool isEditing() const noexcept;
  std::optional<LayerPopupParentContext> popupParentContextForSurface(wl_surface* surface) const;
  std::optional<LayerPopupParentContext> fallbackPopupParentContext() const;
  bool onPointerEvent(const PointerEvent& event);
  void onKeyboardModifiers(std::uint32_t modifiers);
  bool onKeyboardEvent(const KeyboardEvent& event);

  bool enterEdit();

private:
  void applyVisibility();
  void handleConfigReload();
  void syncWallpaperMasks();
  void pruneWallpaperMasks();
  bool runtimeWantsVisible() const noexcept;

  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  OutputWallpaperMaskMap m_wallpaperMasks;
  RuntimeVisibility m_runtimeVisibility = RuntimeVisibility::FollowConfig;
  // Last-seen saved desktop_widgets.enabled; an explicit transition clears the runtime override.
  bool m_lastEnabled = false;
  std::function<void()> m_onEnterEdit;
  std::unique_ptr<DesktopWidgetsHost> m_host;
  std::unique_ptr<DesktopWidgetsEditor> m_editor;
};
