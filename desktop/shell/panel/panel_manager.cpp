#include "shell/panel/panel_manager.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "ipc/ipc_service.h"
#include "shell/panel/open_panel.h"
#include "shell/panel/panel.h"
#include "shell/panel/panel_policy.h"
#include "ui/controls/context_menu_popup.h"
#include "umbriel/desktop_state.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

PanelManager* PanelManager::s_instance = nullptr;

namespace {

  constexpr Logger kLog("panel");

} // namespace

PanelManager::PanelManager() { s_instance = this; }

PanelManager::~PanelManager() {
  m_persistentHost.setPanelClosedCallback(nullptr);
  if (s_instance == this) {
    s_instance = nullptr;
  }
}

PanelManager& PanelManager::instance() { return *s_instance; }

PanelManager* PanelManager::current() noexcept { return s_instance; }

WaylandConnection* PanelManager::wayland() const noexcept { return m_wayland; }

void PanelManager::initialize(
    umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService* config, RenderContext* renderContext
) {
  m_platform = &platform;
  m_wayland = &wayland;
  m_config = config;
  m_renderContext = renderContext;
  m_backdrop.initialize(wayland, *config, *renderContext);
  m_persistentHost.initialize(wayland, config, renderContext);
}

void PanelManager::onOutputChange() {
  destroyLeavingPanel();
  m_backdrop.onOutputChange();
  if (m_open != nullptr) {
    m_open->updateBackdrop();
  }
}

void PanelManager::setOpenSettingsWindowCallback(std::function<void(const std::string&)> callback) {
  m_openSettingsWindow = std::move(callback);
}

void PanelManager::setCloseDesktopWidgetsEditorCallback(std::function<bool()> callback) {
  m_closeDesktopWidgetsEditor = std::move(callback);
}

void PanelManager::openSettingsWindow(const std::string& page) {
  closePanel();
  m_openSettingsWindow(page);
}

void PanelManager::setBarHooks(PanelBarHooks hooks) { m_bars = std::move(hooks); }

void PanelManager::setPanelClosedCallback(std::function<void()> callback) {
  m_panelClosedCallback = std::move(callback);
  m_persistentHost.setPanelClosedCallback([this] {
    if (m_panelClosedCallback) {
      m_panelClosedCallback();
    }
  });
}

void PanelManager::setPanelOpenedCallback(std::function<void()> callback) {
  m_panelOpenedCallback = std::move(callback);
}

void PanelManager::onAttachedBarRevealSettled(wl_output* output, std::string_view barName) {
  if (m_open != nullptr) {
    m_open->onBarRevealSettled(output, barName);
  }
}

void PanelManager::onAttachedBarLayerChanged(
    wl_output* output, std::string_view barName, std::string_view layerPolicy
) {
  if (m_open != nullptr) {
    m_open->onBarLayerChanged(output, barName, layerPolicy);
  }
  if (m_leaving != nullptr) {
    m_leaving->onBarLayerChanged(output, barName, layerPolicy);
  }
}

void PanelManager::registerPanel(const std::string& id, std::unique_ptr<Panel> content) {
  if (content != nullptr && content->isPersistent()) {
    m_persistentHost.registerPanel(id, std::move(content));
    return;
  }
  m_panels[id] = std::move(content);
}

void PanelManager::unregisterPanel(const std::string& id) {
  if (m_persistentHost.hasPanel(id)) {
    m_persistentHost.unregisterPanel(id);
    return;
  }
  auto it = m_panels.find(id);
  if (it == m_panels.end()) {
    return;
  }
  if (m_leaving != nullptr && m_leaving->id() == id) {
    destroyLeavingPanel();
  }
  if (m_open != nullptr && m_open->id() == id) {
    if (m_inTransition) {
      // show() is still on the stack and destroyPanel would free its surface: keep the
      // panel alive and destroy it from the main loop once the open has returned.
      m_retiredActivePanel = std::move(it->second);
      m_panels.erase(it);
      DeferredCall::callLater([this] {
        if (m_open != nullptr && &m_open->panel() == m_retiredActivePanel.get()) {
          destroyPanel();
        }
        m_retiredActivePanel.reset();
      });
      return;
    }
    // A closing panel is still read by its close animation, so do not wait for that to end.
    destroyPanel();
  }
  m_panels.erase(it);
}

void PanelManager::openPanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_inTransition || m_afterCaptureClose) {
    return;
  }

  if (request.output == nullptr && m_platform != nullptr) {
    request.output = m_platform->preferredInteractiveOutput();
    if (request.output == nullptr) {
      return; // no usable output at all, so nothing to open on.
    }
  }

  // Persistent panels live in their own host: opening one must leave the active
  // panel (and any other persistent panel) alone.
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.open(panelId, request.output, request.context, m_bars.slots(request.output));
    return;
  }

  // Keep the initial click anchor and history when another widget on this bar changes the view.
  if (panelId == "control-center"
      && isShowing(panelId)
      && request.output == m_open->output()
      && request.sourceBarName == m_open->sourceBar()) {
    m_open->panel().onOpen(request.context);
    refresh();
    return;
  }

  if (m_closeDesktopWidgetsEditor && !m_closeDesktopWidgetsEditor()) {
    return;
  }

  const auto bars = m_bars.slots(request.output);
  const auto& config = m_config->config();
  std::string sourceBar =
      panel_placement::sourceBar(bars, config.widgets, panelId, config.shell.panelAnchorBar, request.sourceBarName);
  if (m_open != nullptr && m_open->id() == panelId && m_open->canReopen(request, sourceBar)) {
    m_open->reopen();
    return;
  }

  auto it = m_panels.find(panelId);
  if (it == m_panels.end()) {
    kLog.warn("panel manager: unknown panel \"{}\"", panelId);
    return;
  }
  const auto* output = m_wayland->outputs().find(request.output);
  if (output == nullptr || !output->hasUsableGeometry()) {
    kLog.warn("panel manager: no usable output for panel \"{}\"", panelId);
    return;
  }

  // A different panel or placement needs a new surface. On the same output the shade carries over.
  destroyLeavingPanel();
  const bool sameOutput = m_open != nullptr && m_open->output() == request.output;
  const float shade = sameOutput ? m_open->shade() : 0.0F;
  auto next = std::make_unique<OpenPanel>(
      OpenPanel::Context{
          .wayland = *m_wayland,
          .config = *m_config,
          .renderContext = *m_renderContext,
          .backdrop = m_backdrop,
          .bars = m_bars,
          .fullscreenShown = [this](wl_output* target) { return m_platform->hasVisibleFullscreen(target); },
          .dismiss = [this] { closePanel(); },
          .closeFinished =
              [this](OpenPanel& closed) {
                if (&closed == m_leaving.get()) {
                  destroyLeavingPanel();
                } else {
                  destroyPanel();
                }
              },
          .closeContextMenu = [this] { closeActivePopup(); },
          .takeOver = [this](const RenderTarget& target) -> std::optional<PanelCard::Previous> {
            if (m_leaving == nullptr || !m_leaving->waitingForHandOver()) {
              return std::nullopt;
            }
            m_open->takeKeyboard();
            auto previous = m_leaving->handOver(target);
            destroyLeavingPanel();
            return previous;
          },
          .hostTaken =
              [this](const OpenPanel& panel) {
                return m_leaving != nullptr
                    && m_leaving.get() != &panel
                    && m_leaving->output() == panel.output()
                    && m_leaving->hostBar() == panel.hostBar();
              },
      },
      panelId, *it->second, request, std::move(sourceBar), bars, shade
  );
  if (m_open != nullptr) {
    // The same panel cannot be on both surfaces.
    const bool other = m_open->id() != panelId;
    const bool inPlace = other && next->replacesInPlace(*m_open);
    if (inPlace) {
      m_open->waitForHandOver();
    }
    if (inPlace || (other && m_open->leave(sameOutput))) {
      m_leaving = std::move(m_open);
      m_wayland->stopKeyRepeat();
    } else {
      destroyPanel();
    }
  }
  m_open = std::move(next);
  // Guard against re-entrancy: show can process queued Wayland events.
  m_inTransition = true;
  const bool shown = m_open->show();
  m_inTransition = false;
  if (!shown) {
    retire(std::move(m_open));
    destroyLeavingPanel();
    return;
  }
  kLog.debug("panel manager: opened \"{}\"", panelId);
  if (m_panelOpenedCallback) {
    m_panelOpenedCallback();
  }
}

void PanelManager::closePanel(bool animateClose) {
  if (!animateClose) {
    destroyLeavingPanel();
  }
  // An opaque overlay can starve a closing panel of frame callbacks while it still holds keyboard focus.
  if (m_open == nullptr || m_inTransition || (m_open->closing() && (animateClose || m_afterCaptureClose))) {
    return;
  }

  kLog.debug("panel manager: closing \"{}\"", m_open->id());
  if (!animateClose || !m_open->animateClose()) {
    destroyPanel();
  }
}

void PanelManager::closePanelForCapture(std::function<void()> afterClose) {
  if (m_afterCaptureClose) {
    return;
  }
  if (m_open == nullptr || m_inTransition) {
    closePanel(/*animateClose=*/false);
    DeferredCall::callLater(std::move(afterClose));
    return;
  }

  destroyLeavingPanel();
  m_afterCaptureClose = std::move(afterClose);
  if (!m_open->clearForCapture()) {
    destroyPanel();
  }
}

void PanelManager::destroyPanel() {
  // m_open stays in place meanwhile: the panel's onClose() calls back into this class.
  m_open->close();
  m_wayland->stopKeyRepeat();
  finishClose(std::move(m_open));
  if (m_leaving != nullptr && m_leaving->waitingForHandOver()) {
    destroyLeavingPanel(); // The panel it waited for never showed.
  }
  if (m_afterCaptureClose) {
    m_afterCaptureClose();
    m_afterCaptureClose = {};
  }
}

void PanelManager::destroyLeavingPanel() {
  if (m_leaving == nullptr) {
    return;
  }
  wl_output* const output = m_leaving->output();
  const std::string hostBar = m_leaving->hostBar();
  m_leaving->close();
  finishClose(std::move(m_leaving));
  // The bar is free to host the new panel.
  if (m_open != nullptr) {
    m_open->onBarRevealSettled(output, hostBar);
  }
}

void PanelManager::finishClose(std::unique_ptr<OpenPanel> closed) {
  wl_output* const output = closed->output();
  const std::string hostBar = closed->hostBar();
  retire(std::move(closed));
  // Two panels can be joined to the same bar while one replaces the other.
  if (!hostBar.empty() && !isJoinedToBar(output, hostBar)) {
    m_bars.setPanelOpen(output, hostBar, false);
  }
  if (m_panelClosedCallback) {
    m_panelClosedCallback();
  }
}

void PanelManager::retire(std::unique_ptr<OpenPanel> closed) {
  // An input, animation or frame handler of the panel may be what closed it.
  m_retired.push_back(std::move(closed));
  DeferredCall::callLater([this] { m_retired.clear(); });
}

void PanelManager::togglePanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_persistentHost.hasPanel(panelId)) {
    if (m_persistentHost.isOpen(panelId)) {
      m_persistentHost.close(panelId);
      return;
    }
    openPanel(panelId, request);
    return;
  }
  if (isShowing(panelId)) {
    if (panelId == "tray-drawer" && request.output && request.output != m_open->output()) {
      openPanel(panelId, request);
      return;
    }
    if (request.context.empty() || m_open->panel().isContextActive(request.context)) {
      closePanel();
      return;
    }
    if (!request.hasAnchorPosition || !panel_policy::opensNearClick(m_config->config(), panelId, m_open->panel())) {
      m_open->panel().onOpen(request.context);
      refresh();
      return;
    }
  }
  openPanel(panelId, request);
}

void PanelManager::showPanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_persistentHost.hasPanel(panelId)) {
    if (!m_persistentHost.isOpen(panelId)) {
      openPanel(panelId, request);
    }
    return;
  }
  if (isShowing(panelId)) {
    if (!request.context.empty() && !m_open->panel().isContextActive(request.context)) {
      m_open->panel().onOpen(request.context);
    }
    refresh();
    return;
  }
  openPanel(panelId, request);
}

bool PanelManager::onPointerEvent(const PointerEvent& event) {
  // A context menu may belong to a persistent plugin panel, for which the
  // ordinary single-panel host is closed. Route the grabbing popup first.
  if (m_activePopup != nullptr) {
    const bool ignorePointer = m_open != nullptr && m_open->panel().ignorePointerEvent();
    const bool onPopup = (event.surface != nullptr && event.surface == m_activePopup->wlSurface());
    if (ignorePointer && onPopup) {
      return true;
    }
    if (m_activePopup->onPointerEvent(event)) {
      return true;
    }
    if (event.type == PointerEvent::Type::Button && event.pressed) {
      m_activePopup->close();
      return true;
    }
  }

  // Persistent panels own separate surfaces; the host claims only its own.
  if (m_persistentHost.onPointerEvent(event)) {
    return true;
  }
  return m_open != nullptr && !m_inTransition && m_open->onPointerEvent(event);
}

bool PanelManager::isOpen() const noexcept { return m_open != nullptr; }

bool PanelManager::isOpenPanel(std::string_view panelId) const noexcept {
  if (m_persistentHost.hasPanel(panelId)) {
    return m_persistentHost.isOpen(panelId);
  }
  return m_open != nullptr && m_open->id() == panelId;
}

bool PanelManager::isShowing(std::string_view panelId) const noexcept {
  return m_open != nullptr && !m_open->closing() && m_open->id() == panelId;
}

bool PanelManager::isPanelTransitionActive() const noexcept { return m_open != nullptr && m_open->transitionActive(); }

wl_output* PanelManager::attachedPanelOutput() const noexcept { return m_open != nullptr ? m_open->output() : nullptr; }

std::string_view PanelManager::attachedSourceBarName() const noexcept {
  return m_open != nullptr ? std::string_view(m_open->sourceBar()) : std::string_view();
}

std::string_view PanelManager::hostBarName() const noexcept {
  return m_open != nullptr ? std::string_view(m_open->hostBar()) : std::string_view();
}

bool PanelManager::isJoinedToBar(wl_output* output, std::string_view barName) const noexcept {
  const auto joined = [&](const auto& panel) {
    return panel != nullptr && panel->output() == output && panel->hostBar() == barName;
  };
  return joined(m_open) || joined(m_leaving);
}

std::string_view PanelManager::activePanelId() const noexcept {
  return m_open != nullptr ? std::string_view(m_open->id()) : std::string_view();
}

InputDispatcher& PanelManager::inputDispatcher() noexcept { return m_open != nullptr ? m_open->input() : m_idleInput; }

bool PanelManager::isActivePanelContext(std::string_view context) const noexcept {
  return m_open != nullptr && m_open->panel().isContextActive(context);
}

void PanelManager::refresh() {
  m_persistentHost.refresh();
  if (m_open != nullptr) {
    m_open->refresh();
  }
}

void PanelManager::refreshPanel(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.refreshPanel(panelId);
    return;
  }
  if (isOpenPanel(panelId)) {
    refresh();
  }
}

void PanelManager::closePanelById(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.close(std::string(panelId));
    return;
  }
  if (isOpenPanel(panelId)) {
    closePanel();
  }
}

void PanelManager::requestAnimationFrameForPanel(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.requestAnimationFrame(panelId);
    return;
  }
  if (isOpenPanel(panelId)) {
    requestRedraw();
  }
}

void PanelManager::onIconThemeChanged() {
  m_persistentHost.onIconThemeChanged();
  if (m_open != nullptr) {
    m_open->panel().onIconThemeChanged();
    m_open->surface().requestUpdate();
  }
}

void PanelManager::focusArea(InputArea* area) {
  if (m_open != nullptr) {
    m_open->focusArea(area);
  }
}

void PanelManager::requestUpdateOnly() {
  if (m_open != nullptr) {
    m_open->surface().requestUpdateOnly();
  }
}

void PanelManager::requestLayout() {
  if (m_open != nullptr) {
    m_open->requestLayout();
  }
}

void PanelManager::animateLayout(Node& owner, float from, float to, std::function<void(float)> apply) {
  if (m_open && owner.animationManager()) {
    m_open->animateLayout(owner, from, to, std::move(apply));
  } else {
    apply(to);
  }
}

void PanelManager::requestRedraw() {
  if (m_open != nullptr) {
    m_open->surface().requestRedraw();
  }
}

void PanelManager::requestFrameTick() {
  if (m_open != nullptr) {
    m_open->surface().requestFrameTick();
  }
}

void PanelManager::close() { closePanel(); }

void PanelManager::setActivePopup(ContextMenuPopup* popup) {
  if (m_open != nullptr) {
    m_open->closeSelectDropdown();
  }
  if (m_activePopup != popup) {
    closeActivePopup();
  }
  m_activePopup = popup;
}

void PanelManager::clearActivePopup() { m_activePopup = nullptr; }

void PanelManager::closeActivePopup() {
  if (m_activePopup != nullptr) {
    m_activePopup->close();
    m_activePopup = nullptr;
  }
}

bool PanelManager::ownsSurface(wl_surface* surface) const noexcept {
  return m_open != nullptr && surface != nullptr && surface == m_open->surface().wlSurface();
}

void PanelManager::beginAttachedPopup(wl_surface* surface) {
  if (ownsSurface(surface)) {
    m_open->beginAttachedPopup();
  }
}

void PanelManager::endAttachedPopup(wl_surface* surface) {
  if (ownsSurface(surface)) {
    m_open->endAttachedPopup();
  }
}

std::optional<LayerPopupParentContext> PanelManager::popupParentContextForSurface(wl_surface* surface) const noexcept {
  return ownsSurface(surface) ? m_open->popupParentContext() : std::nullopt;
}

std::optional<LayerPopupParentContext> PanelManager::fallbackPopupParentContext() const noexcept {
  return m_open != nullptr ? m_open->popupParentContext() : std::nullopt;
}

std::optional<LayerPopupParentContext>
PanelManager::popupParentContextForPanel(std::string_view panelId) const noexcept {
  if (m_persistentHost.hasPanel(panelId)) {
    return m_persistentHost.popupParentContext(panelId);
  }
  return isOpenPanel(panelId) ? m_open->popupParentContext() : std::nullopt;
}

void PanelManager::onKeyboardFocusLost(wl_surface* surface) {
  m_persistentHost.onKeyboardFocusLost(surface);
  if (surface != nullptr && m_open != nullptr) {
    m_open->onKeyboardFocusLost(surface);
  }
}

bool PanelManager::onKeyboardEvent(const KeyboardEvent& event) {
  return m_persistentHost.onKeyboardEvent(event) || (m_open != nullptr && m_open->onKeyboardEvent(event));
}

void PanelManager::onConfigReloaded() {
  destroyLeavingPanel();
  m_persistentHost.onConfigReloaded();
  if (m_open != nullptr) {
    m_open->onConfigReloaded();
  }
}

std::vector<std::string> PanelManager::availablePanelIds() const {
  std::vector<std::string> ids;
  ids.reserve(m_panels.size());
  for (const auto& entry : m_panels) {
    ids.push_back(entry.first);
  }
  m_persistentHost.appendPanelIds(ids);
  return ids;
}

void PanelManager::registerIpc(IpcService& ipc) {
  auto unknownPanelError = [this](const std::string& panelId) {
    std::vector<std::string> ids = availablePanelIds();
    std::ranges::sort(ids);

    std::string error = "unknown panel \"" + panelId + "\"";
    if (!ids.empty()) {
      error += " (available: " + StringUtils::join(ids, ", ") + ")";
    }
    return std::unexpected(std::move(error));
  };

  ipc.bind(
      pollen::desktop::cli::msg::panelToggle,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        const std::string panelId(args.positionals.front());
        if (!m_panels.contains(panelId) && !m_persistentHost.hasPanel(panelId)) {
          return unknownPanelError(panelId);
        }
        togglePanel(panelId, PanelOpenRequest{.context = args.joinedRemaining});
        return {};
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::panelOpen,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        const std::string panelId(args.positionals.front());
        if (!m_panels.contains(panelId) && !m_persistentHost.hasPanel(panelId)) {
          return unknownPanelError(panelId);
        }
        if (isShowing(panelId)) {
          if (!args.joinedRemaining.empty()) {
            m_open->panel().onOpen(args.joinedRemaining);
            refresh();
          }
          return {};
        }
        openPanel(panelId, PanelOpenRequest{.context = args.joinedRemaining});
        return {};
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::panelClose,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        if (args.positionals.empty()) {
          closePanel();
          return {};
        }
        const std::string panelId(args.positionals.front());
        if (m_persistentHost.hasPanel(panelId)) {
          m_persistentHost.close(panelId);
        } else if (!m_panels.contains(panelId)) {
          return unknownPanelError(panelId);
        } else if (isOpenPanel(panelId)) {
          closePanel();
        }
        return {};
      }
  );
}
