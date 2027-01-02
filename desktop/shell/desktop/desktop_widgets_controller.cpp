#include "shell/desktop/desktop_widgets_controller.h"

#include "config/config_service.h"
#include "core/log.h"
#include "ipc/ipc_service.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/desktop/desktop_widgets_host.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"

#include <algorithm>
#include <utility>

namespace {
  constexpr Logger kLog("desktop-mask");
} // namespace

DesktopWidgetsController::DesktopWidgetsController() = default;

DesktopWidgetsController::~DesktopWidgetsController() = default;

void DesktopWidgetsController::initialize(const DesktopWidgetServices& services) {
  m_wayland = &services.wayland;
  m_config = services.config;
  m_host = std::make_unique<DesktopWidgetsHost>();
  m_host->initialize(services);
  m_editor = std::make_unique<DesktopWidgetsEditor>();
  m_editor->initialize(services);
  m_editor->setExitRequestedCallback([this](bool discard) { exitEdit(discard); });
  if (m_config != nullptr) {
    m_lastEnabled = m_config->config().desktopWidgets.enabled;
    m_config->addReloadCallback([this] { handleConfigReload(); }, "desktop-widgets");
  }
  applyVisibility();
}

void DesktopWidgetsController::registerIpc(IpcService& ipc) {
  const auto edit = [this](bool open) -> IpcService::Result {
    if (open) {
      if (!enterEdit()) {
        return std::unexpected("cannot open edit mode: no usable output");
      }
    } else if (!exitEdit()) {
      return std::unexpected(m_config->lastMutationError());
    }
    return {};
  };
  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsEditOpen, [this, edit](const IpcService::Args& args) {
    auto opened = edit(true);
    if (opened && !args.positionals.empty()) {
      m_editor->setMode(DesktopWidgetsEditor::Mode::ControlCenter);
    }
    return opened;
  });
  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsEditClose, [edit](const IpcService::Args&) { return edit(false); });
  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsEditToggle, [this, edit](const IpcService::Args&) {
    return edit(!isEditing());
  });

  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsShow, [this](const IpcService::Args&) -> IpcService::Result {
    setRuntimeVisibility(RuntimeVisibility::ForceShown);
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsHide, [this](const IpcService::Args&) -> IpcService::Result {
    setRuntimeVisibility(RuntimeVisibility::ForceHidden);
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::desktopWidgetsToggle, [this](const IpcService::Args&) -> IpcService::Result {
    toggleRuntimeVisibility();
    return isEffectivelyVisible();
  });
}

bool DesktopWidgetsController::runtimeWantsVisible() const noexcept {
  switch (m_runtimeVisibility) {
  case RuntimeVisibility::ForceShown:
    return true;
  case RuntimeVisibility::ForceHidden:
    return false;
  case RuntimeVisibility::FollowConfig:
    return m_config != nullptr && m_config->config().desktopWidgets.enabled;
  }
  return false;
}

void DesktopWidgetsController::setRuntimeVisibility(RuntimeVisibility visibility) {
  if (m_runtimeVisibility == visibility) {
    return;
  }
  m_runtimeVisibility = visibility;
  applyVisibility();
}

void DesktopWidgetsController::toggleRuntimeVisibility() {
  setRuntimeVisibility(runtimeWantsVisible() ? RuntimeVisibility::ForceHidden : RuntimeVisibility::ForceShown);
}

bool DesktopWidgetsController::isEffectivelyVisible() const noexcept {
  return m_host && runtimeWantsVisible() && !isEditing();
}

void DesktopWidgetsController::setWallpaperMask(
    std::uint64_t ownerId, const std::string& outputName, std::optional<OutputWallpaperMask> mask
) {
  if (ownerId == 0 || outputName.empty()) {
    kLog.warn("rejected wallpaper mask with missing owner or output");
    return;
  }

  const auto existing = m_wallpaperMasks.find(outputName);
  if (!mask.has_value()) {
    if (existing != m_wallpaperMasks.end() && existing->second.ownerId == ownerId) {
      m_wallpaperMasks.erase(existing);
      syncWallpaperMasks();
    }
    return;
  }

  if (mask->path.empty() || mask->wallpaperPath.empty()) {
    kLog.warn("rejected incomplete wallpaper mask for {}", outputName);
    return;
  }
  if (existing != m_wallpaperMasks.end() && existing->second.ownerId != ownerId) {
    kLog.warn("output {} already has a wallpaper mask owner", outputName);
    return;
  }
  if (m_wayland == nullptr || desktop_widgets::findOutputByKey(*m_wayland, outputName) == nullptr) {
    kLog.warn("rejected wallpaper mask for unknown output {}", outputName);
    return;
  }
  if (m_config == nullptr || m_config->wallpaper().pathFor(outputName) != mask->wallpaperPath) {
    kLog.warn("rejected wallpaper mask for stale wallpaper on {}", outputName);
    return;
  }

  mask->ownerId = ownerId;
  m_wallpaperMasks.insert_or_assign(outputName, std::move(*mask));
  syncWallpaperMasks();
}

void DesktopWidgetsController::clearWallpaperMasks(std::uint64_t ownerId) {
  if (ownerId == 0) {
    return;
  }
  const auto removed =
      std::erase_if(m_wallpaperMasks, [ownerId](const auto& item) { return item.second.ownerId == ownerId; });
  if (removed != 0) {
    syncWallpaperMasks();
  }
}

void DesktopWidgetsController::syncWallpaperMasks() {
  if (m_host != nullptr) {
    m_host->setWallpaperMasks(m_wallpaperMasks);
  }
}

void DesktopWidgetsController::pruneWallpaperMasks() {
  if (m_config == nullptr) {
    m_wallpaperMasks.clear();
    syncWallpaperMasks();
    return;
  }
  const auto removed = std::erase_if(m_wallpaperMasks, [this](const auto& item) {
    return m_config->wallpaper().pathFor(item.first) != item.second.wallpaperPath;
  });
  if (removed != 0) {
    syncWallpaperMasks();
  }
}

void DesktopWidgetsController::onOutputChange() {
  pruneWallpaperMasks();
  if (isEditing()) {
    m_editor->onOutputChange();
  } else if (m_host != nullptr) {
    m_host->onOutputChange();
  }
}

void DesktopWidgetsController::onSecondTick() {
  if (isEditing()) {
    m_editor->onSecondTick();
  } else if (m_host != nullptr) {
    m_host->onSecondTick();
  }
}

bool DesktopWidgetsController::wantsSecondTicks() const {
  return isEditing() ? m_editor->wantsSecondTicks() : m_host && m_host->wantsSecondTicks();
}

void DesktopWidgetsController::requestUpdate() {
  if (isEditing()) {
    m_editor->requestUpdate();
  } else if (m_host != nullptr) {
    m_host->requestUpdate();
  }
}

void DesktopWidgetsController::requestLayout() {
  if (isEditing()) {
    m_editor->requestLayout();
  } else if (m_host != nullptr) {
    m_host->requestLayout();
  }
}

void DesktopWidgetsController::requestRedraw() {
  if (isEditing()) {
    m_editor->requestRedraw();
  } else if (m_host != nullptr) {
    m_host->requestRedraw();
  }
}

bool DesktopWidgetsController::enterEdit() {
  if (isEditing()) {
    return true;
  }
  if (m_config == nullptr) {
    return false;
  }
  if (m_onEnterEdit) {
    m_onEnterEdit();
  }
  // Overlap the spectrum listeners during handoff so PipeWire doesn't reset the stream.
  m_editor->open(m_config->config().desktopWidgets);
  if (!isEditing()) {
    return false;
  }
  m_host->hide();
  return true;
}

bool DesktopWidgetsController::exitEdit(bool discard) {
  if (!isEditing()) {
    return true;
  }
  // Reload callbacks run synchronously. Keep the editor in charge until the commit succeeds.
  if (!discard
      && !m_config->setDesktopWidgetsState(m_editor->original(), m_editor->snapshot(), &m_editor->homeEdits())) {
    m_editor->showSaveError(m_config->lastMutationError());
    return false;
  }
  if (runtimeWantsVisible()) {
    m_host->show(m_config->config().desktopWidgets.profile());
  }
  m_editor->close();
  return true;
}

void DesktopWidgetsController::setOnEnterEditCallback(std::function<void()> callback) {
  m_onEnterEdit = std::move(callback);
}

bool DesktopWidgetsController::isEditing() const noexcept { return m_editor && m_editor->isOpen(); }

std::optional<LayerPopupParentContext>
DesktopWidgetsController::popupParentContextForSurface(wl_surface* surface) const {
  return isEditing() ? m_editor->popupParentContextForSurface(surface) : std::nullopt;
}

std::optional<LayerPopupParentContext> DesktopWidgetsController::fallbackPopupParentContext() const {
  return isEditing() ? m_editor->fallbackPopupParentContext() : std::nullopt;
}

bool DesktopWidgetsController::onPointerEvent(const PointerEvent& event) {
  if (isEditing()) {
    return m_editor->onPointerEvent(event);
  }
  return m_host && m_host->onPointerEvent(event);
}

void DesktopWidgetsController::onKeyboardModifiers(std::uint32_t modifiers) {
  if (isEditing()) {
    m_editor->onKeyboardModifiers(modifiers);
  }
}

bool DesktopWidgetsController::onKeyboardEvent(const KeyboardEvent& event) {
  return isEditing() && m_editor->onKeyboardEvent(event);
}

void DesktopWidgetsController::applyVisibility() {
  if (!m_host || !m_config) {
    return;
  }
  if (isEffectivelyVisible()) {
    m_host->show(m_config->config().desktopWidgets.profile());
  } else {
    m_host->hide();
  }
}

void DesktopWidgetsController::handleConfigReload() {
  const auto& change = m_config->lastChange();
  const bool enabled = m_config->config().desktopWidgets.enabled;
  if (enabled != m_lastEnabled) {
    m_lastEnabled = enabled;
    m_runtimeVisibility = RuntimeVisibility::FollowConfig;
  }
  pruneWallpaperMasks();
  if (isEditing()) {
    if (change.plugins || change.shell) {
      m_editor->refreshWidgets();
    } else if (change.calendar) {
      m_editor->requestLayout();
    }
    return;
  }
  if (change.desktopWidgets || change.wallpaper) {
    applyVisibility();
  }
  if (change.plugins) {
    m_host->reloadPluginWidgets();
  }
  if (change.calendar || change.shell) {
    m_host->requestLayout();
  }
}
