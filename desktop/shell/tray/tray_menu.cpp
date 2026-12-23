#include "shell/tray/tray_menu.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "dbus/tray/tray_service.h"
#include "i18n/i18n.h"
#include "shell/panel/panel_manager.h"
#include "shell/panel/panel_surface_style.h"
#include "shell/tray/tray_identifier.h"
#include "shell/tray/tray_settings.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace {

  constexpr Logger kLog("tray");

  constexpr std::int32_t kPinToggleEntryId = -2147000000;

  bool containsTrayWidget(const std::vector<std::string>& widgets) {
    return std::ranges::contains(widgets, tray::kCanonicalTrayWidgetName);
  }

  void closeTrayDrawerPanelIfOpen() {
    auto& panelManager = PanelManager::instance();
    if (panelManager.isOpenPanel("tray-drawer")) {
      panelManager.close();
    }
  }

  bool trayDrawerEnabled(ConfigService* config) {
    return config != nullptr && tray::resolvedTrayOptions(*config).options.drawerMode;
  }

  // Convert an icon name like "audio-input-microphone-symbolic" to a readable label like "Audio Input Microphone".
  std::string iconNameToLabel(std::string_view iconName) {
    // Strip trailing "-symbolic"
    constexpr std::string_view kSymbolicSuffix = "-symbolic";
    if (iconName.ends_with(kSymbolicSuffix)) {
      iconName.remove_suffix(kSymbolicSuffix.size());
    }
    std::string out;
    out.reserve(iconName.size());
    bool capitaliseNext = true;
    for (char c : iconName) {
      if (c == '-') {
        out.push_back(' ');
        capitaliseNext = true;
      } else if (capitaliseNext) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        capitaliseNext = false;
      } else {
        out.push_back(c);
      }
    }
    return out;
  }

  std::vector<ContextMenuControlEntry> menuRows(const std::vector<TrayMenuEntry>& entries) {
    std::vector<ContextMenuControlEntry> rows;
    rows.reserve(entries.size());
    for (const auto& entry : entries) {
      rows.push_back(
          ContextMenuControlEntry{
              .id = entry.id,
              .label = entry.label,
              .enabled = entry.enabled,
              .separator = entry.separator,
              .hasSubmenu = entry.hasSubmenu,
              .checkmark = entry.checkmark,
              .radio = entry.radio,
              .toggleState = entry.toggleState,
          }
      );
    }
    return rows;
  }

  // Top-level rows without a label are named after their icon.
  std::vector<ContextMenuControlEntry> topLevelRows(const std::vector<TrayMenuEntry>& entries) {
    auto rows = menuRows(entries);
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].label.empty()) {
        rows[i].label = iconNameToLabel(entries[i].iconName);
      }
    }
    return rows;
  }

  std::optional<BarConfig> resolveTrayBarConfig(ConfigService* config, WaylandConnection* wayland, wl_output* output) {
    if (config == nullptr) {
      return std::nullopt;
    }

    const WaylandOutput* wlOutput = nullptr;
    if (wayland != nullptr && output != nullptr) {
      wlOutput = wayland->outputs().find(output);
    }

    std::optional<BarConfig> fallback;
    for (const auto& base : config->config().bars) {
      BarConfig resolved = base;
      if (wlOutput != nullptr) {
        resolved = pollen::desktop::config::resolveForOutput(base, config->config().shell, *wlOutput);
      }
      if (!resolved.enabled) {
        continue;
      }
      if (!fallback.has_value()) {
        fallback = resolved;
      }
      if (containsTrayWidget(resolved.startWidgets)
          || containsTrayWidget(resolved.centerWidgets)
          || containsTrayWidget(resolved.endWidgets)) {
        return resolved;
      }
    }
    return fallback;
  }

  struct PopupPlacement {
    std::int32_t anchorX = 0;
    std::int32_t anchorY = 0;
    std::int32_t anchorWidth = 1;
    std::int32_t anchorHeight = 1;
    std::uint32_t anchor = XDG_POSITIONER_ANCHOR_NONE;
    std::uint32_t gravity = XDG_POSITIONER_GRAVITY_TOP;
    std::int32_t offsetX = 0;
    std::int32_t offsetY = 2;
    ContextSubmenuDirection submenuDirection = ContextSubmenuDirection::Right;
  };

  PopupPlacement
  popupPlacementForBar(const BarConfig& bar, std::int32_t anchorX, std::int32_t anchorY, float contentScale) {
    const std::int32_t kGap =
        std::max(2, static_cast<std::int32_t>(std::lround(Style::spaceMd * std::max(0.1F, contentScale))));
    const std::int32_t iconSize = std::clamp(bar.thickness - 10, 16, 40);
    const std::int32_t halfIcon = iconSize / 2;
    PopupPlacement placement{
        .anchorX = anchorX - halfIcon,
        .anchorY = anchorY - halfIcon,
        .anchorWidth = iconSize,
        .anchorHeight = iconSize,
    };

    if (bar.position == "bottom") {
      placement.anchor = XDG_POSITIONER_ANCHOR_TOP;
      placement.gravity = XDG_POSITIONER_GRAVITY_TOP;
      placement.offsetX = 0;
      placement.offsetY = -kGap;
      placement.submenuDirection = ContextSubmenuDirection::Right;
      return placement;
    }

    if (bar.position == "left") {
      placement.anchor = XDG_POSITIONER_ANCHOR_RIGHT;
      placement.gravity = XDG_POSITIONER_GRAVITY_RIGHT;
      placement.offsetX = kGap;
      placement.offsetY = 0;
      placement.submenuDirection = ContextSubmenuDirection::Right;
      return placement;
    }

    if (bar.position == "right") {
      placement.anchor = XDG_POSITIONER_ANCHOR_LEFT;
      placement.gravity = XDG_POSITIONER_GRAVITY_LEFT;
      placement.offsetX = -kGap;
      placement.offsetY = 0;
      placement.submenuDirection = ContextSubmenuDirection::Left;
      return placement;
    }

    placement.anchor = XDG_POSITIONER_ANCHOR_BOTTOM;
    placement.gravity = XDG_POSITIONER_GRAVITY_BOTTOM;
    placement.offsetX = 0;
    placement.offsetY = kGap;
    placement.submenuDirection = ContextSubmenuDirection::Right;
    return placement;
  }

} // namespace

void TrayMenu::initialize(
    WaylandConnection& wayland, ConfigService* config, TrayService* tray, RenderContext* renderContext
) {
  m_wayland = &wayland;
  m_config = config;
  m_tray = tray;
  m_renderContext = renderContext;
}

void TrayMenu::onTrayChanged() {
  if (!m_visible) {
    return;
  }

  auto previousEntries = std::move(m_entries);
  refreshEntries();
  if (m_entries.empty()) {
    close();
    return;
  }
  bool needsRebuild = false;
  if (m_entries != previousEntries) {
    resizeMainSurfaceToEntries();
    needsRebuild = true;
  }

  // Some dbusmenu providers rebuild submenu children only after the submenu is
  // opened. Refresh visible submenu rows in place so activation uses fresh ids.
  for (std::size_t levelIndex = 0; levelIndex < m_submenuLevels.size(); ++levelIndex) {
    auto& level = m_submenuLevels[levelIndex];
    if (level.popup == nullptr || level.parentEntryId == 0 || m_tray == nullptr) {
      continue;
    }
    const auto refreshedEntries = m_tray->menuEntriesForParent(m_activeItemId, level.parentEntryId);
    if (refreshedEntries.empty() || refreshedEntries == level.entries) {
      continue;
    }
    level.entries = refreshedEntries;
    closeSubmenusFrom(levelIndex + 1);
    needsRebuild = true;
  }

  for (std::size_t levelIndex = 0; levelIndex < m_submenuLevels.size(); ++levelIndex) {
    auto& level = m_submenuLevels[levelIndex];
    if (level.pendingParentEntryId == 0 || level.popup != nullptr) {
      continue;
    }
    const auto parentId = level.pendingParentEntryId;
    const auto rowCenterY = level.pendingRowCenterY;
    level.pendingParentEntryId = 0;
    level.pendingRowCenterY = 0.0F;
    openSubmenuAtLevel(levelIndex, parentId, rowCenterY);
    needsRebuild = true;
    break;
  }

  if (needsRebuild) {
    rebuildScenes();
  }
}

void TrayMenu::toggleForItem(const std::string& itemId) {
  if (itemId.empty()) {
    close();
    return;
  }

  if (m_visible && itemId == m_activeItemId) {
    close();
    return;
  }

  // popup_done fires on press; setOnClick fires on release. By the time we get here
  // the menu is already closed (m_visible = false) even though the user is closing it.
  // Suppress reopening if the same item was dismissed within the last 300 ms.
  if (!m_visible && itemId == m_lastClosedItemId) {
    const auto elapsed = std::chrono::steady_clock::now() - m_lastCloseTime;
    if (elapsed < std::chrono::milliseconds(300)) {
      m_lastClosedItemId.clear();
      return;
    }
  }

  m_activeItemId = itemId;
  m_lastButtonSerial = 0;

  // Some dbusmenu servers only materialize menu rows after receiving "opened".
  // Emit this before the first fetch so we don't render a persistent empty menu.
  if (m_tray != nullptr) {
    m_tray->notifyMenuOpened(m_activeItemId);
  }

  refreshEntries();

  m_visible = true;
  ensureSurface();
  if (m_popup == nullptr) {
    close();
    return;
  }

  rebuildScenes();
}

void TrayMenu::close() {
  if (!m_visible) {
    return;
  }
  m_lastClosedItemId = m_activeItemId;
  m_lastCloseTime = std::chrono::steady_clock::now();
  m_visible = false;
  m_lastButtonSerial = 0;
  // Stop any in-flight retry: continuing to hit GetLayout while the user is
  // spam-clicking the tray is what wedges Electron's dbusmenu handler.
  m_retryTimer.stop();
  closeSubmenu();
  // Send the "closed" event before tearing down the surface so the server
  // has a chance to reset its internal open-state before the next open.
  if (m_tray != nullptr && !m_activeItemId.empty()) {
    m_tray->notifyMenuClosed(m_activeItemId);
  }
  destroySurface();
  if (m_closedCallback) {
    m_closedCallback();
  }
}

void TrayMenu::setClosedCallback(std::function<void()> callback) { m_closedCallback = std::move(callback); }

void TrayMenu::onThemeChanged() { requestLayout(); }

void TrayMenu::requestLayout() {
  if (!m_visible) {
    return;
  }
  if (m_popup != nullptr) {
    m_popup->requestLayout();
  }
  for (auto& level : m_submenuLevels) {
    if (level.popup != nullptr) {
      level.popup->requestLayout();
    }
  }
}

bool TrayMenu::onKeyboardEvent(const KeyboardEvent& event) {
  if (!m_visible) {
    return false;
  }
  if (event.pressed && !event.preedit && KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    DeferredCall::callLater([this] { close(); });
  }
  // The menu holds a modal grab while open; swallow keys so they don't leak.
  return true;
}

bool TrayMenu::onPointerEvent(const PointerEvent& event) {
  if (!m_visible || m_popup == nullptr) {
    return false;
  }

  const auto dispatch = [this, &event](TrayMenuPopup& popup) {
    // Recorded before dispatching: activating a row reads it.
    if (event.type == PointerEvent::Type::Button && event.serial != 0 && popup.receives(event)) {
      m_lastButtonSerial = event.serial;
    }
    return popup.onPointerEvent(event);
  };

  // Route to top-most submenu first; it holds the active grab when open.
  for (std::size_t idx = m_submenuLevels.size(); idx > 0; --idx) {
    auto* popup = m_submenuLevels[idx - 1].popup.get();
    if (popup != nullptr && dispatch(*popup)) {
      return true;
    }
  }

  const bool consumed = dispatch(*m_popup);
  if (event.type == PointerEvent::Type::Button && event.pressed && !consumed) {
    close();
  }
  return consumed;
}

void TrayMenu::onFontChanged() { requestLayout(); }

void TrayMenu::refreshEntries() {
  m_retryTimer.stop();
  m_entries.clear();
  if (m_tray == nullptr || m_activeItemId.empty()) {
    return;
  }
  m_entries = m_tray->menuEntries(m_activeItemId);
  if (!m_entries.empty() && trayDrawerEnabled(m_config)) {
    const bool pinned = activeItemPinned();
    m_entries.insert(
        m_entries.begin(),
        TrayMenuEntry{
            .id = kPinToggleEntryId,
            .label = i18n::tr(pinned ? "tray.menu.unpin" : "tray.menu.pin"),
            .iconName = {},
            .iconData = {},
            .enabled = true,
            .visible = true,
            .separator = false,
            .hasSubmenu = false,
        }
    );
  }
  if (m_entries.empty()) {
    m_entries.push_back(
        TrayMenuEntry{
            .id = -1,
            .label = i18n::tr("tray.menu.empty"),
            .iconName = {},
            .iconData = {},
            .enabled = false,
            .visible = true,
            .separator = false,
            .hasSubmenu = false,
        }
    );
    // Short retry window for apps that need a moment to populate after registration.
    // LayoutUpdated from TrayService will also trigger a refresh via onTrayChanged,
    // so this is just a fallback for servers that don't emit it reliably.
    scheduleEntryRetry(0);
  }
}

void TrayMenu::scheduleEntryRetry(int attempt) {
  // Delays: 300ms, 900ms, 2000ms (total window ~3s). Kept small on purpose:
  // longer retry loops hammer the server while the user is clicking and that is
  // what wedges Electron's dbusmenu handler.
  constexpr int kDelays[] = {300, 900, 2000};
  constexpr int kMaxAttempts = static_cast<int>(sizeof(kDelays) / sizeof(kDelays[0]));
  if (attempt >= kMaxAttempts || m_tray == nullptr) {
    return;
  }
  const auto delay = std::chrono::milliseconds(kDelays[attempt]);
  const std::string capturedItemId = m_activeItemId;
  m_retryTimer.start(delay, [this, attempt, capturedItemId] {
    // Abort if the menu closed or the user switched tray items; we only retry
    // while the placeholder menu is still visible to the user.
    if (!m_visible || m_tray == nullptr || m_activeItemId != capturedItemId) {
      return;
    }
    auto fresh = m_tray->menuEntries(capturedItemId);
    if (fresh.empty()) {
      scheduleEntryRetry(attempt + 1);
      return;
    }
    kLog.debug("tray menu recovered (attempt {}) for id={}", attempt + 1, capturedItemId);
    m_entries = std::move(fresh);
    if (!m_entries.empty() && trayDrawerEnabled(m_config)) {
      const bool pinned = activeItemPinned();
      m_entries.insert(
          m_entries.begin(),
          TrayMenuEntry{
              .id = kPinToggleEntryId,
              .label = i18n::tr(pinned ? "tray.menu.unpin" : "tray.menu.pin"),
              .iconName = {},
              .iconData = {},
              .enabled = true,
              .visible = true,
              .separator = false,
              .hasSubmenu = false,
          }
      );
    }
    resizeMainSurfaceToEntries();
    rebuildScenes();
  });
}

bool TrayMenu::ownsSurface(wl_surface* surface) const noexcept {
  if (surface == nullptr) {
    return false;
  }
  if (m_popup != nullptr && m_popup->ownsSurface(surface)) {
    return true;
  }
  return std::ranges::any_of(m_submenuLevels, [surface](const SubmenuLevel& level) {
    return level.popup != nullptr && level.popup->ownsSurface(surface);
  });
}

void TrayMenu::ensureSurface() {
  if (m_popup != nullptr) {
    return;
  }
  if (m_wayland == nullptr || m_renderContext == nullptr) {
    return;
  }

  wl_surface* parentWlSurface = m_wayland->lastPointerSurface();
  auto* parentLayerSurface = m_wayland->extension<LayerShell>().layerSurfaceFor(parentWlSurface);
  wl_output* output = m_wayland->lastPointerOutput();
  const std::uint32_t serial = m_wayland->lastInputSerial();

  if (parentLayerSurface == nullptr || output == nullptr || serial == 0) {
    kLog.debug(
        "tray menu: missing popup anchor context (parent={}, output={}, serial={})", parentLayerSurface != nullptr,
        output != nullptr, serial
    );
    return;
  }

  int anchorX = 0;
  int anchorY = 0;
  if (m_wayland->hasPointerPosition()) {
    anchorX = static_cast<int>(m_wayland->lastPointerX());
    anchorY = static_cast<int>(m_wayland->lastPointerY());
  }

  auto popup = std::make_unique<TrayMenuPopup>(
      *m_wayland, *m_renderContext, m_config, output, topLevelRows(m_entries),
      TrayMenuPopupCallbacks{
          .onActivate =
              [this](const ContextMenuControlEntry& entry) {
                if (entry.id == kPinToggleEntryId) {
                  DeferredCall::callLater([this] {
                    toggleActiveItemPinned();
                    close();
                    closeTrayDrawerPanelIfOpen();
                  });
                  return;
                }
                activateEntryDeferred(entry.id);
              },
          .onSubmenuOpen = [this](
                               const ContextMenuControlEntry& entry, float rowCenterY
                           ) { openSubmenuAtLevel(0, entry.id, rowCenterY); },
          .onDismissed = [this] { close(); },
      }
  );

  PopupPlacement placement{};
  if (const auto bar = resolveTrayBarConfig(m_config, m_wayland, output); bar.has_value()) {
    placement = popupPlacementForBar(*bar, anchorX, anchorY, shell::panel_surface::contentScale(m_config));
    anchorX = placement.anchorX;
    anchorY = placement.anchorY;
  }
  const auto popupConfig = PopupSurfaceConfig{
      .anchorX = anchorX,
      .anchorY = anchorY,
      .anchorWidth = placement.anchorWidth,
      .anchorHeight = placement.anchorHeight,
      .anchor = placement.anchor,
      .gravity = placement.gravity,
      .offsetX = placement.offsetX,
      .offsetY = placement.offsetY,
      .serial = serial,
  };

  // Layer-shell popups inherit their parent's keyboard interactivity. A bar is
  // None, so without this the grabbing popup would get no keyboard focus and ESC
  // could not reach it. Flip a None parent to OnDemand before the popup maps; a
  // parent that already takes keyboard (the tray drawer panel) is left alone.
  const LayerSurface* parentOwner = m_wayland->extension<LayerShell>().layerSurfaceOwnerFor(parentWlSurface);
  if (parentOwner != nullptr && parentOwner->keyboardInteractivity() == LayerShellKeyboard::None) {
    m_keyboardBarLayerSurface = parentLayerSurface;
    m_keyboardBarWlSurface = parentWlSurface;
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        parentLayerSurface, static_cast<std::uint32_t>(LayerShellKeyboard::OnDemand)
    );
    wl_surface_commit(parentWlSurface);
  }

  if (!popup->openOnLayer(parentLayerSurface, popupConfig, placement.submenuDirection)) {
    kLog.debug("tray menu: failed to create popup surface");
    restoreBarKeyboardInteractivity();
    return;
  }

  m_parentWlSurface = parentWlSurface;
  m_popup = std::move(popup);
}

void TrayMenu::resizeMainSurfaceToEntries() {
  if (m_popup == nullptr) {
    return;
  }

  m_popup->setEntries(topLevelRows(m_entries));
  if (m_popup->sizeMatchesEntries()) {
    return;
  }

  closeSubmenu();
  m_popup->resizeToEntries();
}

void TrayMenu::destroySurface() {
  m_popup.reset();
  m_parentWlSurface = nullptr;
  restoreBarKeyboardInteractivity();
}

void TrayMenu::restoreBarKeyboardInteractivity() {
  zwlr_layer_surface_v1* layerSurface = m_keyboardBarLayerSurface;
  wl_surface* wlSurface = m_keyboardBarWlSurface;
  m_keyboardBarLayerSurface = nullptr;
  m_keyboardBarWlSurface = nullptr;
  // The parent (a bar or the tray drawer panel) can be destroyed while the menu
  // is open. Its proxies are then freed, so only touch it while still registered.
  if (layerSurface == nullptr
      || m_wayland == nullptr
      || m_wayland->extension<LayerShell>().layerSurfaceFor(wlSurface) != layerSurface) {
    return;
  }
  zwlr_layer_surface_v1_set_keyboard_interactivity(layerSurface, static_cast<std::uint32_t>(LayerShellKeyboard::None));
  wl_surface_commit(wlSurface);
}

void TrayMenu::rebuildScenes() {
  uiAssertNotRendering("TrayMenu::rebuildScenes");
  if (!m_visible) {
    return;
  }
  if (m_popup != nullptr) {
    m_popup->setEntries(topLevelRows(m_entries));
  }
  for (auto& level : m_submenuLevels) {
    if (level.popup != nullptr) {
      level.popup->setEntries(menuRows(level.entries));
    }
  }
}

std::optional<TrayItemInfo> TrayMenu::activeTrayItem() const {
  if (m_tray == nullptr || m_activeItemId.empty()) {
    return std::nullopt;
  }
  const auto allItems = m_tray->items();
  const auto it = std::ranges::find(allItems, m_activeItemId, &TrayItemInfo::id);
  if (it == allItems.end()) {
    return std::nullopt;
  }
  return *it;
}

bool TrayMenu::activeItemPinned() const {
  if (m_config == nullptr) {
    return false;
  }
  const auto item = activeTrayItem();
  if (!item.has_value()) {
    return false;
  }
  const auto resolved = tray::resolvedTrayOptions(*m_config);
  return std::ranges::any_of(resolved.options.pinnedItems, [&](const auto& token) {
    return tray::pinnedTokenMatchesItem(token, *item);
  });
}

bool TrayMenu::toggleActiveItemPinned() {
  if (m_config == nullptr) {
    return false;
  }
  const auto item = activeTrayItem();
  if (!item.has_value()) {
    return false;
  }

  std::vector<std::string> pinned = tray::resolvedTrayOptions(*m_config).options.pinnedItems;
  std::erase_if(pinned, [](const std::string& token) {
    return status_icons::looksGenericStatusItemName(token) || tray::isTransientUniqueIdentifier(token);
  });
  const bool currentlyPinned =
      std::ranges::any_of(pinned, [&](const std::string& token) { return tray::pinnedTokenMatchesItem(token, *item); });

  if (currentlyPinned) {
    std::erase_if(pinned, [&](const std::string& token) { return tray::pinnedTokenMatchesItem(token, *item); });
    kLog.info(
        "tray pin removed token for id={} itemName='{}' title='{}' sniTitle='{}' icon='{}' process='{}' "
        "bus='{}'",
        item->id, item->itemName, item->title, item->statusNotifierTitle, item->iconName, item->processName,
        item->busName
    );
  } else {
    std::string token = tray::preferredPinToken(*item);
    if (token.empty()) {
      kLog.info(
          "tray pin skipped: no stable token for id={} itemName='{}' title='{}' sniTitle='{}' icon='{}' "
          "process='{}' bus='{}' objectPath='{}'",
          item->id, item->itemName, item->title, item->statusNotifierTitle, item->iconName, item->processName,
          item->busName, item->objectPath
      );
      return false;
    }
    kLog.info(
        "tray pin added token='{}' for id={} itemName='{}' title='{}' sniTitle='{}' icon='{}' process='{}' "
        "bus='{}'",
        token, item->id, item->itemName, item->title, item->statusNotifierTitle, item->iconName, item->processName,
        item->busName
    );
    pinned.push_back(token);
  }

  return m_config->setOverride({"widget", std::string(tray::kCanonicalTrayWidgetName), "pinned"}, pinned);
}

void TrayMenu::closeSubmenu() { closeSubmenusFrom(0); }

void TrayMenu::closeSubmenusFrom(std::size_t levelIndex) {
  if (levelIndex >= m_submenuLevels.size()) {
    return;
  }

  for (std::size_t idx = m_submenuLevels.size(); idx > levelIndex; --idx) {
    auto& level = m_submenuLevels[idx - 1];
    if (m_tray != nullptr && !m_activeItemId.empty() && level.parentEntryId != 0) {
      m_tray->notifyMenuClosed(m_activeItemId, level.parentEntryId);
    }
    level.popup.reset();
    level.entries.clear();
    level.parentEntryId = 0;
    level.pendingParentEntryId = 0;
    level.pendingRowCenterY = 0.0F;
  }
}

void TrayMenu::openSubmenuAtLevel(std::size_t levelIndex, std::int32_t parentEntryId, float rowCenterY) {
  closeSubmenusFrom(levelIndex);

  if (m_tray == nullptr) {
    return;
  }
  if (levelIndex > m_submenuLevels.size()) {
    return;
  }
  const TrayMenuPopup* parent = levelIndex == 0 ? m_popup.get() : m_submenuLevels[levelIndex - 1].popup.get();
  if (parent == nullptr) {
    return;
  }

  if (m_submenuLevels.size() <= levelIndex) {
    m_submenuLevels.resize(levelIndex + 1);
  }
  auto& level = m_submenuLevels[levelIndex];

  level.entries = m_tray->menuEntriesForParent(m_activeItemId, parentEntryId);
  if (level.entries.empty()) {
    level.pendingParentEntryId = parentEntryId;
    level.pendingRowCenterY = rowCenterY;
    return;
  }
  level.pendingParentEntryId = 0;
  level.pendingRowCenterY = 0.0F;
  level.parentEntryId = parentEntryId;
  m_tray->notifyMenuOpened(m_activeItemId, parentEntryId);

  auto popup = std::make_unique<TrayMenuPopup>(
      *m_wayland, *m_renderContext, m_config, parent->output(), menuRows(level.entries),
      TrayMenuPopupCallbacks{
          .onActivate = [this](const ContextMenuControlEntry& entry) { activateEntryDeferred(entry.id); },
          .onSubmenuOpen = [this, levelIndex](
                               const ContextMenuControlEntry& entry, float centerY
                           ) { openSubmenuAtLevel(levelIndex + 1, entry.id, centerY); },
          .onDismissed = [this, levelIndex] { closeSubmenusFrom(levelIndex); },
      }
  );
  if (!popup->openBesideRow(*parent, rowCenterY)) {
    kLog.debug("tray submenu: failed to create child popup surface");
    level.entries.clear();
    level.parentEntryId = 0;
    return;
  }

  level.popup = std::move(popup);
}

void TrayMenu::activateEntryDeferred(std::int32_t entryId) {
  if (m_tray == nullptr || m_activeItemId.empty()) {
    return;
  }
  const std::string itemId = m_activeItemId;
  const std::uint32_t activationSerial = m_lastButtonSerial;
  DeferredCall::callLater([this, itemId, entryId, activationSerial] {
    if (m_tray != nullptr) {
      (void)m_tray->activateMenuEntry(itemId, entryId, activationSerial);
    }
    close();
    closeTrayDrawerPanelIfOpen();
  });
}
