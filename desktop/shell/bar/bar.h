#pragma once

#include "shell/bar/bar_context.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/bar_services.h"
#include "shell/bar/bar_workspace_peek.h"
#include "shell/bar/widget_action_dispatcher.h"
#include "shell/bar/widget_factory.h"
#include "shell/dialogs/layer_popup_host.h"
#include "shell/panel/panel_placement.h"
#include "wayland/surface.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class ConfigService;
class ContextMenuPopup;
class WaylandConnection;
class IdleInhibitor;
class IpcService;
class LayerSurface;
struct PointerEvent;
struct wl_surface;

class Bar {
public:
  Bar();
  ~Bar();

  // `autoHideSuppressed` tells whether something outside the bar, such as its open panel, keeps it shown.
  void initialize(
      const BarServices& services, IpcService& ipc, std::function<bool(const BarInstance&)> autoHideSuppressed,
      std::function<void(wl_output*)> barRaised
  );
  void reload();
  void closeAllInstances();
  bool isVisible() const noexcept;
  void onOutputChange();
  // Call again after mapping another editor surface to restack the bars above it.
  void setDesktopEditing(BarEditMode mode);
  void onWorkspaceChanged();
  void scheduleSmartAutoHideReevaluation();
  void onSecondTick();
  // True when any bar widget renders a value that changes every second, so the
  // time source should wake on second boundaries.
  bool wantsSecondTicks() const;
  void refresh();
  void requestLayout();
  // Re-run auto-hide after a panel closes so unrelated bars are not left visible.
  void reevaluateAutoHide();
  // A panel closed without the pointer moving (key press, etc.). Hover state is
  // unchanged, so no hover event will re-arm the tooltip for the widget the pointer
  // is still sitting on; do it here. No-op when the pointer is not on a bar.
  void rearmTooltipForHoveredWidget();
  // Grabbed popups often swallow Leave; resync pointerInside from the compositor
  // then re-run auto-hide (tray menus, same pattern as dock context menus).
  void reevaluateAutoHideAfterPopup();
  // Requests a redraw on every bar surface without re-running widget update/layout.
  // Intended for reactive restyling (palette changes) where the scene graph has
  // already been mutated in place and only a repaint is needed.
  void requestRedraw();
  bool onEditMenuPointerEvent(const PointerEvent& event);
  bool onPointerEvent(const PointerEvent& event);
  // Runs the right-click action for empty space on the bar nearest a point on the output. False without a bar.
  bool rightClickNearest(wl_output* output, float x, float y);
  std::optional<LayerPopupParentContext> popupParentContextForSurface(wl_surface* surface) const noexcept;
  std::optional<LayerPopupParentContext> preferredPopupParentContext(wl_output* output) const noexcept;
  // Returns the bar surface rects on the given output in output-local logical
  // coordinates. Used by the panel click shield to keep clicks on bar widgets
  // flowing to the bar instead of dismissing the active panel.
  std::vector<InputRect> surfaceRectsForOutput(wl_output* output) const;
  // Bar surfaces that are visually shown and can anchor a Wayland idle inhibitor.
  std::vector<wl_surface*> caffeineAnchorSurfaces() const;
  // Promotes/demotes an Auto-layer bar as an attached panel opens/closes.
  void setAttachedPanelOpen(wl_output* output, std::string_view barName, bool open);
  LayerSurface* panelHostSurface(wl_output* output, std::string_view barName) const noexcept;
  // Every bar on the output as the panel placement sees it. Borrows each instance's config.
  std::vector<panel_placement::BarSlot> panelBarSlots(wl_output* output) const;
  // True when an attached panel may start its reveal animation: non-autohide bars, or autohide
  // bars that have finished sliding into their resting position.
  bool isAttachedPanelBarSettled(wl_output* output, std::string_view barName) const noexcept;
  void revealAutoHideForAttachedPanel(wl_output* output, std::string_view barName);
  // See PanelBarHooks::follow and PanelBarHooks::slide.
  void followAttachedPanel(wl_output* output, std::string_view barName, float progress, bool opening);
  std::optional<BarSlide> attachedPanelSlide(wl_output* output, std::string_view barName) const noexcept;
  void beginAttachedPopup(wl_surface* surface);
  void endAttachedPopup(wl_surface* surface);

  const std::vector<std::unique_ptr<BarInstance>>& instances() const noexcept { return m_instances; }
  // Shows or hides one bar until told otherwise. A hidden bar has no edge trigger and reserves no space.
  void setInstanceVisible(BarInstance& instance, bool visible);

private:
  void openEditMenu(BarInstance& instance, const PointerEvent& event);
  void closeEditMenu();
  void reportEditResult(bool staged);
  void syncInstances();
  void createInstance(const WaylandOutput& output, std::size_t barIndex, const BarConfig& barConfig);
  void reevaluateSmartAutoHide();
  BarInstance* instanceForSurface(wl_surface* surface) const noexcept;
  BarInstance* instanceForBar(wl_output* output, std::string_view barName) const noexcept;

  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  IdleInhibitor* m_idleInhibitor = nullptr;
  std::optional<WidgetFactory> m_widgetFactory;
  std::optional<BarContext> m_context;
  std::vector<std::unique_ptr<BarInstance>> m_instances;
  // Wall-clock minute of the last full second-tick update, so minute-changing
  // widgets refresh on the first tick of a new minute even when it lands off
  // the :00 boundary (after suspend, a clock step, or the lock screen).
  std::chrono::sys_time<std::chrono::minutes> m_lastTickMinute;

  // Snapshot of the config fields the bar depends on. Used to skip reloads
  // triggered by unrelated config changes (theme, weather, idle, etc.).
  std::vector<BarConfig> m_lastBars;
  std::unordered_map<std::string, WidgetConfig> m_lastWidgets;
  AppIconSource m_lastAppIconSource = AppIconSource::DESKTOP;
  // Plugin enable/disable changes which widget types resolve, so a plugins-only
  // config change must also rebuild widgets.
  PluginsConfig m_lastPlugins;
  float m_lastOutlineWidth = 0.0F;
  ShellConfig::ScreenFrameConfig m_lastScreenFrame;

  // Surface → BarInstance mapping for pointer event routing
  std::unordered_map<wl_surface*, BarInstance*> m_surfaceMap;
  BarInstance* m_hoveredInstance = nullptr;
  std::unique_ptr<ContextMenuPopup> m_editMenu;
  pollen::desktop::bar::WidgetActionDispatcher m_actionDispatcher;
  std::optional<BarWorkspacePeek> m_workspacePeek;
  bool m_smartAutoHideReevalQueued = false;
};
