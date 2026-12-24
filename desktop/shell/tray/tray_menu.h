#pragma once

#include "core/timer_manager.h"
#include "dbus/tray/tray_service.h"
#include "shell/tray/tray_menu_popup.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct BarConfig;
class ConfigService;
class RenderContext;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;
struct wl_surface;
struct zwlr_layer_surface_v1;

class TrayMenu {
public:
  TrayMenu() = default;

  void initialize(WaylandConnection& wayland, ConfigService* config, TrayService* tray, RenderContext* renderContext);
  void onTrayChanged();

  void toggleForItem(const TrayService::MenuRequest& request);
  void close();
  void onFontChanged();
  void onThemeChanged();
  void requestLayout();
  void setClosedCallback(std::function<void()> callback);
  bool isOpen() const noexcept { return m_visible; }
  wl_output* output() const noexcept { return m_popup != nullptr ? m_popup->output() : nullptr; }
  // The surface the menu popup is anchored to (bar or tray drawer), captured when
  // the menu opened and kept until it closes.
  wl_surface* parentSurface() const noexcept { return m_parentWlSurface; }
  bool ownsSurface(wl_surface* surface) const noexcept;

  bool onPointerEvent(const PointerEvent& event);
  // Consumes keys while the menu is open (modal grab); Cancel closes it.
  bool onKeyboardEvent(const KeyboardEvent& event);

private:
  void refreshEntries();
  void scheduleEntryRetry(int attempt);
  void ensureSurface(const BarConfig* bar);
  void resizeMainSurfaceToEntries();
  void destroySurface();
  void restoreBarKeyboardInteractivity();
  void rebuildScenes();
  void openSubmenuAtLevel(std::size_t levelIndex, std::int32_t parentEntryId, float rowCenterY);
  void closeSubmenu();
  void closeSubmenusFrom(std::size_t levelIndex);
  void activateEntryDeferred(std::int32_t entryId);
  std::optional<TrayItemInfo> activeTrayItem() const;
  bool activeItemPinned() const;
  bool toggleActiveItemPinned();

  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  TrayService* m_tray = nullptr;
  RenderContext* m_renderContext = nullptr;

  std::string m_activeItemId;
  std::vector<std::string> m_pinPath;
  std::vector<std::string> m_pinnedItems;
  std::vector<TrayMenuEntry> m_entries;
  std::unique_ptr<TrayMenuPopup> m_popup;

  // Bar layer surface (owned by the bar) whose keyboard interactivity is flipped
  // to OnDemand while the menu is open so the grabbing popup inherits keyboard
  // focus, then restored to None on close.
  zwlr_layer_surface_v1* m_keyboardBarLayerSurface = nullptr;
  wl_surface* m_keyboardBarWlSurface = nullptr;
  wl_surface* m_parentWlSurface = nullptr;
  bool m_visible = false;
  std::uint32_t m_lastButtonSerial = 0;
  std::string m_lastClosedItemId;
  std::chrono::steady_clock::time_point m_lastCloseTime;

  struct SubmenuLevel {
    std::vector<TrayMenuEntry> entries;
    std::int32_t parentEntryId = 0;
    std::int32_t pendingParentEntryId = 0;
    float pendingRowCenterY = 0.0F;
    std::unique_ptr<TrayMenuPopup> popup;
  };
  std::vector<SubmenuLevel> m_submenuLevels;

  Timer m_retryTimer;
  std::function<void()> m_closedCallback;
};
