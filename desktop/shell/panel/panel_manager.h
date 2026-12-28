#pragma once

#include "render/scene/input_dispatcher.h"
#include "shell/dialogs/layer_popup_host.h"
#include "shell/panel/panel_backdrop.h"
#include "shell/panel/panel_bar_hooks.h"
#include "shell/panel/panel_open_request.h"
#include "shell/panel/persistent_panel_host.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class ConfigService;
namespace umbriel {
  class DesktopState;
}
class ContextMenuPopup;
class InputArea;
class IpcService;
class Node;
class OpenPanel;
class Panel;
class RenderContext;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;
struct wl_output;
struct wl_surface;

// Which panels exist, and which one is open. At most one ordinary panel is on screen at a time; persistent panels have
// their own host.
class PanelManager {
public:
  PanelManager();
  ~PanelManager();

  PanelManager(const PanelManager&) = delete;
  PanelManager& operator=(const PanelManager&) = delete;

  static PanelManager& instance();
  static PanelManager* current() noexcept;

  void initialize(
      umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService* config, RenderContext* renderContext
  );
  void onOutputChange();

  // Receives the page to open the Settings app on.
  void setOpenSettingsWindowCallback(std::function<void(const std::string&)> callback);
  void setCloseDesktopWidgetsEditorCallback(std::function<bool()> callback);
  // Closes any open panel first.
  void openSettingsWindow(const std::string& page = "");
  void setBarHooks(PanelBarHooks hooks);
  void setPanelClosedCallback(std::function<void()> callback);
  void setPanelOpenedCallback(std::function<void()> callback);
  // Called when an auto-hide bar finishes revealing for an attached panel open.
  void onAttachedBarRevealSettled(wl_output* output, std::string_view barName);
  // Keeps an open attached panel in sync with a runtime bar-layer-set change.
  void onAttachedBarLayerChanged(wl_output* output, std::string_view barName, std::string_view layerPolicy);

  void registerPanel(const std::string& id, std::unique_ptr<Panel> content);
  // Drops a previously registered panel, closing it first if it is open. Used to
  // retire plugin-backed panels on a plugin enable/disable/reload.
  void unregisterPanel(const std::string& id);
  // Every currently registered panel id (regular and persistent), unsorted.
  std::vector<std::string> availablePanelIds() const;

  void openPanel(const std::string& panelId, PanelOpenRequest request = {});
  void closePanel(bool animateClose = true);
  // Call outside input dispatch to clear the displayed buffer before closing and running the action.
  void closePanelForCapture(std::function<void()> afterClose);
  void togglePanel(const std::string& panelId, PanelOpenRequest request = {});
  // Opens the panel on the request's context, like togglePanel, but never closes
  // it: an open panel just switches context. For prompts that must reach the user.
  void showPanel(const std::string& panelId, PanelOpenRequest request);

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);
  void onKeyboardFocusLost(wl_surface* surface);

  bool isOpen() const noexcept;
  bool isOpenPanel(std::string_view panelId) const noexcept;
  bool isPanelTransitionActive() const noexcept;
  // Output the active panel is on; null when none is open.
  wl_output* attachedPanelOutput() const noexcept;
  // Bar that opened the active panel; empty when none was recorded.
  std::string_view attachedSourceBarName() const noexcept;
  // Bar the active panel is joined to. Empty when it floats or grows from the frame or display edge.
  std::string_view hostBarName() const noexcept;
  // Whether the active panel, or the one it is replacing, is joined to this bar.
  bool isJoinedToBar(wl_output* output, std::string_view barName) const noexcept;
  std::string_view activePanelId() const noexcept;
  // True when a panel is open and it reports the given context as active (e.g. control-center tab).
  bool isActivePanelContext(std::string_view context) const noexcept;
  std::optional<LayerPopupParentContext> popupParentContextForSurface(wl_surface* surface) const noexcept;
  std::optional<LayerPopupParentContext> fallbackPopupParentContext() const noexcept;
  std::optional<LayerPopupParentContext> popupParentContextForPanel(std::string_view panelId) const noexcept;

  RenderContext* renderContext() const noexcept { return m_renderContext; }
  WaylandConnection* wayland() const noexcept;

  void setActivePopup(ContextMenuPopup* popup);
  void clearActivePopup();

  void refresh();
  // Refresh a single panel by id, whichever host owns it. Used by content that
  // knows which panel it belongs to (e.g. a plugin panel's new UI tree).
  void refreshPanel(std::string_view panelId);
  // Close a panel by id, whichever host owns it.
  void closePanelById(std::string_view panelId);
  // Arms the next frame tick for a panel by id, whichever host owns it. Requests
  // a redraw: that queues a frame and flags the frame callback to run the panel's
  // onFrameTick, so a panel can sustain its own animation loop without knowing
  // which host it lives in.
  void requestAnimationFrameForPanel(std::string_view panelId);
  void onConfigReloaded();
  void onIconThemeChanged();
  void focusArea(InputArea* area);
  // The open panel's dispatcher, or one without a scene while no panel is open.
  InputDispatcher& inputDispatcher() noexcept;
  void requestUpdateOnly();
  void requestLayout();
  // Animate a layout change inside the open panel. The fitted card follows each frame directly.
  void animateLayout(Node& owner, float from, float to, std::function<void(float)> apply);
  // Requests a redraw on the active panel surface without re-running panel
  // update/layout. Used for reactive palette restyling.
  void requestRedraw();
  void requestFrameTick();
  void close();
  void beginAttachedPopup(wl_surface* surface);
  void endAttachedPopup(wl_surface* surface);

  void registerIpc(IpcService& ipc);

private:
  static PanelManager* s_instance;

  // Whether this panel is the open one and not already closing.
  bool isShowing(std::string_view panelId) const noexcept;
  bool ownsSurface(wl_surface* surface) const noexcept;
  void closeActivePopup();
  void destroyPanel();
  void destroyLeavingPanel();
  // Closes a panel already taken out of its slot.
  void finishClose(std::unique_ptr<OpenPanel> closed);
  void retire(std::unique_ptr<OpenPanel> closed);

  umbriel::DesktopState* m_platform = nullptr;
  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  std::function<void(const std::string&)> m_openSettingsWindow;
  std::function<bool()> m_closeDesktopWidgetsEditor;
  PanelBarHooks m_bars;
  std::function<void()> m_panelClosedCallback;
  std::function<void()> m_panelOpenedCallback;
  PanelBackdrop m_backdrop;
  PersistentPanelHost m_persistentHost;
  std::function<void()> m_afterCaptureClose;
  // May belong to the open panel or to a persistent one.
  ContextMenuPopup* m_activePopup = nullptr;
  InputDispatcher m_idleInput;
  // Set while OpenPanel::show() runs.
  bool m_inTransition = false;

  // m_panels must be destroyed before these: they may own nodes that refer to their animations.
  std::unique_ptr<OpenPanel> m_open;
  // The panel m_open replaced, while its close animation runs. Only visual: it takes no input and no updates.
  std::unique_ptr<OpenPanel> m_leaving;
  // Closed panels whose handlers may still be on the stack; destroyed from the main loop.
  std::vector<std::unique_ptr<OpenPanel>> m_retired;
  std::unordered_map<std::string, std::unique_ptr<Panel>> m_panels;
  // Active panel unregistered while its surface was initializing; destroyed once the open finishes.
  std::unique_ptr<Panel> m_retiredActivePanel;
};
